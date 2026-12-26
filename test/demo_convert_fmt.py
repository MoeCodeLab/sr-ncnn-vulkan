"""同步图片格式转换、缩放、切片重排与质量覆盖示例（无需 init / initSet）。
Synchronous image format conversion, resize, slice rearrangement, and per-call quality demo (no init / initSet required).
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
    res = sr.convert(data, "webp")
    if not res or not res["data"]:
        err = (res["error"] if res else "") or sr.getLastError()
        raise RuntimeError(f"convert failed: {err}")
    out_data = res["data"]
    out_path = OUTPUT_DIR / f"convert.{res['format']}"
    out_path.write_bytes(out_data)
    print(
        f"Saved: {out_path} ({res['inFormat']} {res['inWidth']}x{res['inHeight']} -> "
        f"{res['format']} {res['outWidth']}x{res['outHeight']}, {len(data)} -> {len(out_data)} bytes, "
        f"tick={res['tick']:.3f}s)"
    )

    # 2. 格式转换并缩放（同时指定 width 和 height）
    # 2. Format conversion with resize (both width and height must be > 0)
    resized_res = sr.convert(data, "png", width=160, height=120)
    if not resized_res or not resized_res["data"]:
        err = (resized_res["error"] if resized_res else "") or sr.getLastError()
        raise RuntimeError(f"convert resize failed: {err}")
    resized = resized_res["data"]
    resized_path = OUTPUT_DIR / f"convert_160x120.{resized_res['format']}"
    resized_path.write_bytes(resized)
    print(
        f"Saved: {resized_path} ({resized_res['outWidth']}x{resized_res['outHeight']}, "
        f"{resized_res['bitDepth']}-bit, {len(resized)} bytes, tick={resized_res['tick']:.3f}s)"
    )

    # 3. 切片重排 + 单次质量覆盖（全程释放 GIL）
    # 3. Slice rearrangement + per-call quality override (GIL released)
    sliced_res = sr.convertSlices(data, 10, format="webp", quality=80)
    if not sliced_res or not sliced_res["data"]:
        err = (sliced_res["error"] if sliced_res else "") or sr.getLastError()
        raise RuntimeError(f"convertSlices failed: {err}")
    sliced_path = OUTPUT_DIR / f"convert_slices.{sliced_res['format']}"
    sliced_path.write_bytes(sliced_res["data"])
    print(
        f"Saved: {sliced_path} ({sliced_res['outWidth']}x{sliced_res['outHeight']}, "
        f"{len(sliced_res['data'])} bytes, tick={sliced_res['tick']:.3f}s)"
    )


if __name__ == "__main__":
    main()
