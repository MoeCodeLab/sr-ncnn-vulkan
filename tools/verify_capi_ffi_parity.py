#!/usr/bin/env python3
"""Verify 1:1 ABI parity between include/sr_vulkan_c.h, Dart FFI bindings, and compiled DLL/SO."""

import argparse
import ctypes
import pathlib
import re
import sys


def parse_c_functions(header: str) -> dict[str, int]:
    # Strip C comments
    clean = re.sub(r"/\*.*?\*/", "", header, flags=re.DOTALL)
    clean = re.sub(r"//.*", "", clean)
    funcs: dict[str, int] = {}
    for m in re.finditer(r"SR_API\s+[^;]*?\b(sr_c_[a-z0-9_]+)\s*\(([^)]*)\)\s*;", clean, re.DOTALL):
        name = m.group(1)
        params_raw = m.group(2).strip()
        if not params_raw or params_raw == "void":
            argc = 0
        else:
            argc = len([p for p in params_raw.split(",") if p.strip()])
        funcs[name] = argc
    return funcs


def parse_c_structs(header: str) -> dict[str, list[tuple[str, int | None]]]:
    clean = re.sub(r"/\*.*?\*/", "", header, flags=re.DOTALL)
    clean = re.sub(r"//.*", "", clean)
    structs: dict[str, list[tuple[str, int | None]]] = {}
    for m in re.finditer(r"typedef\s+struct\s+(sr_[a-z0-9_]+)\s*\{([^}]*)\}\s*\1\s*;", clean, re.DOTALL):
        sname = m.group(1)
        fields: list[tuple[str, int | None]] = []
        for stmt in m.group(2).split(";"):
            stmt = stmt.strip()
            if not stmt:
                continue
            arr_m = re.search(r"\b([a-z0-9_]+)\s*\[\s*(\d+)\s*\]$", stmt)
            if arr_m:
                fields.append((arr_m.group(1), int(arr_m.group(2))))
            else:
                id_m = re.search(r"\b([a-z0-9_]+)$", stmt)
                if id_m:
                    fields.append((id_m.group(1), None))
        structs[sname] = fields
    return structs


def parse_dart_bindings(dart: str) -> tuple[dict[str, int], dict[str, list[tuple[str, int | None]]]]:
    funcs: dict[str, int] = {}
    # Match lookup + method declaration inside SrVulkanBindings
    lookup_names = set(re.findall(r"'(sr_c_[a-z0-9_]+)'", dart))
    for name in lookup_names:
        m = re.search(rf"\b{name}\s*\(([^)]*)\)\s*=>", dart, re.DOTALL)
        if not m:
            raise RuntimeError(f"Dart lookup '{name}' has no matching wrapper method")
        params_raw = m.group(1).strip()
        if not params_raw:
            argc = 0
        else:
            argc = len([p for p in params_raw.split(",") if p.strip()])
        funcs[name] = argc

    structs: dict[str, list[tuple[str, int | None]]] = {}
    for m in re.finditer(r"final\s+class\s+(sr_[a-z0-9_]+)\s+extends\s+ffi\.Struct\s*\{([^}]*)\}", dart, re.DOTALL):
        sname = m.group(1)
        body = m.group(2)
        fields: list[tuple[str, int | None]] = []
        pending_arr: int | None = None
        for line in body.splitlines():
            line = line.strip()
            arr_m = re.search(r"@ffi\.Array\.multi\(\[(\d+)\]\)", line)
            if arr_m:
                pending_arr = int(arr_m.group(1))
                continue
            field_m = re.search(r"external\s+.*?\b([a-z0-9_]+)\s*;", line)
            if field_m:
                fields.append((field_m.group(1), pending_arr))
                pending_arr = None
        structs[sname] = fields
    return funcs, structs


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--lib", help="Optional path to compiled sr_vulkan_c DLL/SO/DYLIB to verify exports at runtime")
    args = parser.parse_args()

    repo_root = pathlib.Path(__file__).resolve().parent.parent
    c_header = (repo_root / "include" / "sr_vulkan_c.h").read_text(encoding="utf-8")
    dart_src = (repo_root / "packages" / "sr_vulkan_flutter" / "lib" / "src" / "bindings_generated.dart").read_text(encoding="utf-8")

    c_funcs = parse_c_functions(c_header)
    c_structs = parse_c_structs(c_header)
    d_funcs, d_structs = parse_dart_bindings(dart_src)

    errors: list[str] = []

    if set(c_funcs.keys()) != set(d_funcs.keys()):
        missing = sorted(set(c_funcs) - set(d_funcs))
        extra = sorted(set(d_funcs) - set(c_funcs))
        if missing:
            errors.append(f"Missing Dart bindings for C functions: {missing}")
        if extra:
            errors.append(f"Extra Dart bindings not in C header: {extra}")

    for name in sorted(set(c_funcs) & set(d_funcs)):
        if c_funcs[name] != d_funcs[name]:
            errors.append(f"Arity mismatch for {name}: C={c_funcs[name]} vs Dart={d_funcs[name]}")

    if set(c_structs.keys()) != set(d_structs.keys()):
        errors.append(f"Struct set mismatch: C={sorted(c_structs)} vs Dart={sorted(d_structs)}")

    for sname in sorted(set(c_structs) & set(d_structs)):
        if c_structs[sname] != d_structs[sname]:
            errors.append(f"Struct field layout mismatch in {sname}:\n  C:    {c_structs[sname]}\n  Dart: {d_structs[sname]}")

    if args.lib:
        lib = ctypes.CDLL(args.lib)
        for name in sorted(c_funcs):
            if not hasattr(lib, name):
                errors.append(f"Exported symbol missing from binary {args.lib}: {name}")
        if not errors:
            lib.sr_c_abi_version.restype = ctypes.c_uint32
            lib.sr_c_get_version.restype = ctypes.c_char_p
            lib.sr_c_get_features.restype = ctypes.c_uint32
            abi = lib.sr_c_abi_version()
            ver = lib.sr_c_get_version().decode("utf-8")
            feat = lib.sr_c_get_features()
            print(f"Runtime DLL check OK: version={ver} abi={abi} features=0x{feat:08x}")

    if errors:
        for e in errors:
            print(f"ERROR: {e}", file=sys.stderr)
        return 1

    print(
        f"OK: 100% parity verified ({len(c_funcs)} C functions, {len(c_structs)} structs) "
        f"between include/sr_vulkan_c.h and bindings_generated.dart."
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
