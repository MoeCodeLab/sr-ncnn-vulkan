"""Stage the Windows Python package without swapping binaries in the source tree."""
import argparse
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("arch", choices=["x64", "arm64"])
    parser.add_argument("--wheel", action="store_true")
    args = parser.parse_args()
    root = Path(__file__).resolve().parents[1]
    version = re.search(r"project\(sr-vulkan VERSION ([\d.]+)", (root / "src/CMakeLists.txt").read_text(encoding="utf-8"))[1]
    tag = {"x64": "win_amd64", "arm64": "win_arm64"}[args.arch]
    suffix = "-arm64" if args.arch == "arm64" else ""
    target = root / f"sr-vulkan-v{version}-windows{suffix}"
    with tempfile.TemporaryDirectory(prefix="sr-windows-") as tmp:
        work = Path(tmp)
        pkg = work / "sr_vulkan"
        pkg.mkdir()
        for file in ("README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
            shutil.copy2(root / file, work)
        for pattern in ("*.py", "*.pyi", "py.typed"):
            for file in (root / "sr_vulkan").glob(pattern):
                shutil.copy2(file, pkg)
        shutil.copy2(args.binary, pkg / "sr_vulkan.pyd")
        if args.wheel:
            shutil.copy2(root / "setup2.py", work)
            subprocess.check_call(
                [sys.executable, "-B", "setup2.py", "bdist_wheel",
                 "--plat-name", tag, "--dist-dir", str(root / "dist")], cwd=work,
            )
            print(root / "dist" / f"sr_vulkan-{version}-cp38-abi3-{tag}.whl")
        # Build a fresh distribution directory with only the intended files.
        stage = work / "stage"
        stage.mkdir()
        for file in ("README.md", "LICENSE", "THIRD_PARTY_NOTICES.md"):
            shutil.copy2(work / file, stage)
        shutil.copytree(pkg, stage / "sr_vulkan")
        shutil.copytree(root / "test", stage / "test",
                        ignore=shutil.ignore_patterns("results", "sr-tmp", "__pycache__", "*.pyc"))
        if target.is_symlink() or target.resolve() != target or target.parent != root:
            raise RuntimeError(f"Cannot replace redirected stage {target}")
        if target.exists():
            if not (target / "sr_vulkan/sr_vulkan.pyd").is_file():
                raise RuntimeError(f"Unexpected contents in {target}")
            shutil.rmtree(target)
        shutil.copytree(stage, target)
        print("Staged", target)


if __name__ == "__main__":
    main()
