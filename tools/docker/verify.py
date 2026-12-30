"""Validate release archives before grouping them by ABI. Run in /work."""
import base64
import csv
import hashlib
import io
import re
import subprocess
import sys
import zipfile
from pathlib import Path

MACHINES = {
    "linux-x86_64": 62,
    "linux-aarch64": 183,
    "android-x86_64": 62,
    "android-arm64-v8a": 183,
    "android-armeabi-v7a": 40,
}
NDK_TRIPLES = {
    "arm64-v8a": "aarch64-linux-android",
    "armeabi-v7a": "arm-linux-androideabi",
    "x86_64": "x86_64-linux-android",
}
NDK_LIBS = Path("in/android-ndk-r27d/toolchains/llvm/prebuilt/linux-x86_64/sysroot/usr/lib")
HEADER = Path("src/main/include/sr_vulkan_c.h").read_bytes()
EXPORTS = set(re.findall(r"\b(sr_c_\w+)\s*\(", re.sub(r"/\*.*?\*/", "", HEADER.decode(), flags=re.S)))


def one(folder, pattern):
    matches = list(folder.glob(pattern))
    assert len(matches) == 1, (folder, pattern, matches)
    return matches[0]


def readelf(file, option):
    return subprocess.check_output(["readelf", "-W", option, file], text=True)


def symbols(file):
    exported, required = set(), set()
    for row in readelf(file, "--dyn-syms").splitlines():
        fields = row.split()
        if len(fields) < 8 or fields[4] not in ("GLOBAL", "WEAK"):
            continue
        name = fields[7].split("@")[0]
        if fields[6] != "UND":
            exported.add(name)
        elif fields[4] == "GLOBAL":
            required.add(name)
    return exported, required


def inspect(arch, file, data, symbol):
    file.parent.mkdir(parents=True, exist_ok=True)
    file.write_bytes(data)
    machine = int.from_bytes(data[18:20], "little")
    assert data[:4] == b"\x7fELF" and machine == MACHINES[arch], (file, machine)
    dynamic = readelf(file, "-d")
    assert "/work/" not in dynamic, (file, "build path leaked")
    libraries = re.findall(r"Shared library: \[(.*?)\]", dynamic)
    defined, required = symbols(file)
    assert symbol in defined, (file, symbol)
    if symbol == "sr_c_get_features":
        assert EXPORTS <= defined, (file, EXPORTS - defined)
    if arch.startswith("android-"):
        loads = [int(row.split()[-1], 16) for row in readelf(file, "-l").splitlines()
                 if row.strip().startswith("LOAD ")]
        assert loads and min(loads) >= 16384 and "TEXTREL" not in dynamic, (file, loads)
        if symbol == "heif_init":
            assert "libde265.so" in libraries
        if symbol == "PyInit_sr_vulkan":
            assert any(s.startswith("Py") for s in required), (file, "no Python imports")
    print(file, len(data), libraries)
    return libraries, required


def check_wheel(path):
    with zipfile.ZipFile(path) as archive:
        assert archive.testzip() is None, path
        record, = [n for n in archive.namelist() if n.endswith(".dist-info/RECORD")]
        for name, digest, size in csv.reader(io.StringIO(archive.read(record).decode())):
            if digest:
                data = archive.read(name)
                sha = base64.urlsafe_b64encode(hashlib.sha256(data).digest()).rstrip(b"=")
                assert digest == "sha256=" + sha.decode() and int(size) == len(data), (path, name)
        metadata = archive.read(record[:-6] + "WHEEL").decode()
        assert "Tag: " + path.stem.split("-", 2)[2] in metadata, (path, metadata)
        return {n: archive.read(n) for n in archive.namelist()
                if "/_libs/" in n or n.endswith("sr_vulkan.so")}


def check_android_links(arch, folder, imports):
    abi = arch.removeprefix("android-")
    sysroot = NDK_LIBS / NDK_TRIPLES[abi] / "24"
    python = folder / "libpython3.11.so"
    with zipfile.ZipFile(f"in/target-3.11.14-0-{abi}.zip") as target:
        python.write_bytes(target.read(f"jniLibs/{abi}/libpython3.11.so"))
    for file, (needed, required) in imports.items():
        providers = set()
        for lib in needed:
            assert Path(lib).name == lib
            dependency = folder / lib if lib == "libde265.so" else sysroot / lib
            providers.update(symbols(dependency)[0])
        if file.name == "sr_vulkan.so":
            providers.update(s for s in symbols(python)[0] if s.startswith(("Py", "_Py")))
        assert required <= providers, (file, sorted(required - providers))
        print(abi, file, len(required), "required imports resolved")


def verify(arch):
    folder = Path("work/final-check") / arch
    android = arch.startswith("android-")
    platform = ("android_24_" + arch[8:].replace("-", "_") if android
                else "manylinux_2_35_" + arch[6:])
    main, heif = Path("out/main"), Path("out/heif")
    wheel = one(main, f"*-cp38-abi3-{platform}.whl")
    plugin = one(heif, f"*-py3-none-{platform}.whl")
    runtime = one(heif, f"*-{arch}.zip")
    files = [wheel, plugin, runtime]
    imports = {}
    module = folder / "sr_vulkan.so"
    data = check_wheel(wheel)["sr_vulkan/sr_vulkan.so"]
    imports[module] = inspect(arch, module, data, "PyInit_sr_vulkan")

    libraries = check_wheel(plugin)
    with zipfile.ZipFile(runtime) as archive:
        assert archive.testzip() is None and len(libraries) == 2
        assert archive.read("licenses/NOTICE.md") and archive.read("licenses/LGPL-3.0.txt")
        for name, data in libraries.items():
            file = folder / Path(name).name
            assert archive.read("lib/" + file.name) == data
            symbol = "heif_init" if "heif" in file.name else "de265_get_version"
            imports[file] = inspect(arch, file, data, symbol)

    for profile in ("standard", "full"):
        sdk = one(main, f"*-{arch}-{profile}.zip")
        files.append(sdk)
        with zipfile.ZipFile(sdk) as archive:
            assert archive.testzip() is None
            assert archive.read("include/sr_vulkan_c.h") == HEADER
            assert "SR_CODEC_PROFILE=" + profile.upper() in archive.read("profile.txt").decode()
            lib, = [n for n in archive.namelist() if n.endswith("/libsr_vulkan_c.so")]
            file = folder / profile / "libsr_vulkan_c.so"
            imports[file] = inspect(arch, file, archive.read(lib), "sr_c_get_features")
    if android:
        check_android_links(arch, folder, imports)

    lines = []
    with zipfile.ZipFile(f"out/{arch}.bundle", "w", zipfile.ZIP_STORED) as archive:
        for path in files:
            name = path.relative_to("out").as_posix()
            data = path.read_bytes()
            lines.append(hashlib.sha256(data).hexdigest() + "  " + name)
            archive.writestr(name, data)
        archive.writestr("SHA256SUMS", "\n".join(lines) + "\n")
    print(arch, "OK")


if __name__ == "__main__":
    if not __debug__ or not sys.argv[1:]:
        raise SystemExit("Use python3 tools/verify.py <platform> without -O")
    assert len(EXPORTS) == 63
    for target in sys.argv[1:]:
        verify(target)
