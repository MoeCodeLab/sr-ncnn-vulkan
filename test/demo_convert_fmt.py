"""同步图片格式转换与缩放示例（无需 init / initSet）。
Synchronous image format conversion and resize demo (no init / initSet required).
"""

from pathlib import Path
from sr_vulkan import sr_vulkan as sr

SCRIPT_DIR = Path(__file__).resolve().parent
OUTPUT_DIR = SCRIPT_DIR / "sr-tmp"


def main():
    data = (SCRIPT_DIR / "0.jpg").read_bytes()
    OUTPUT_DIR.mkdir(exist_ok=True)

    # 1. 纯格式转换（支持 jpg/png/webp/bmp/jxl 等）
    # 1. Format conversion only (supports jpg/png/webp/bmp/jxl, etc.)
    out_data = sr.convert(data, "webp")
    if not out_data:
        raise RuntimeError(f"convert failed: {sr.getLastError()}")
    out_path = OUTPUT_DIR / "convert.webp"
    out_path.write_bytes(out_data)
    print(f"Saved: {out_path} ({len(data)} -> {len(out_data)} bytes)")

    # 2. 格式转换并缩放（同时指定 width 和 height）
    # 2. Format conversion with resize (both width and height must be > 0)
    resized = sr.convert(data, "png", width=160, height=120)
    if not resized:
        raise RuntimeError(f"convert resize failed: {sr.getLastError()}")
    resized_path = OUTPUT_DIR / "convert_160x120.png"
    resized_path.write_bytes(resized)
    print(f"Saved: {resized_path} ({len(resized)} bytes)")


if __name__ == "__main__":
    main()
