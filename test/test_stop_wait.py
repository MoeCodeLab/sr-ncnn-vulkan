"""Native lifecycle barrier, stop(wait=True), metadata, and decodeRaw regression tests.

Kept outside ``test/integration/`` so non-native unittest discovery stays fast and isolated.
Run directly:
    python -B test_stop_wait.py
    python -B test_stop_wait.py --models ../models
"""

import argparse
import io
from pathlib import Path
import struct
import sys
import threading
import time
import zlib

REPO_ROOT = Path(__file__).resolve().parents[1]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from sr_vulkan import sr_vulkan as sr


def _make_png_bytes(width: int, height: int, bit_depth: int = 8, rgba: bool = False) -> bytes:
    """Create a minimal valid 8-bit or 16-bit RGB/RGBA PNG in pure Python."""
    color_type = 6 if rgba else 2
    channels = 4 if rgba else 3

    def _chunk(tag: bytes, payload: bytes) -> bytes:
        crc = zlib.crc32(tag + payload) & 0xFFFFFFFF
        return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", crc)

    ihdr = struct.pack(">IIBBBBB", width, height, bit_depth, color_type, 0, 0, 0)
    raw = bytearray()
    for y in range(height):
        raw.append(0)  # filter type 0
        for x in range(width):
            if bit_depth == 8:
                vals = [min(255, x * 8), min(255, y * 12), 128]
                if rgba:
                    vals.append(200)
                raw.extend(vals)
            else:
                vals16 = [min(65535, x * 2048), min(65535, y * 3072), 32768]
                if rgba:
                    vals16.append(50000)
                for v in vals16:
                    raw.extend(struct.pack(">H", v))
    idat = zlib.compress(bytes(raw))
    return b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) + _chunk(b"IDAT", idat) + _chunk(b"IEND", b"")


def test_version_capabilities_and_model_metadata() -> None:
    assert sr.getVersion() == "3.3.0", f"unexpected version: {sr.getVersion()!r}"
    assert getattr(sr, "HAS_SYNC_STOP", False) is True, "HAS_SYNC_STOP must be True"

    models = sr.getModelList()
    assert len(models) > 0, "expected built-in models"
    auto_models = []
    for item in models:
        assert "isAutoRoute" in item and isinstance(item["isAutoRoute"], bool)
        assert "routeTargets" in item and isinstance(item["routeTargets"], list)
        if item["isAutoRoute"]:
            auto_models.append(item)
            assert len(item["routeTargets"]) >= 2, f"auto-route model missing targets: {item}"
    assert len(auto_models) >= 2, f"expected built-in auto-route models, got {len(auto_models)}"

    # Built-in model cannot be unregistered
    first_builtin = next(m for m in models if m["isBuiltin"])
    assert sr.unregisterModel(first_builtin["index"]) == -1

    # Custom model register + unregister
    custom_idx = sr.registerModel("custom_test_model_1", "custom_dir", 2, engine="realesrgan")
    assert custom_idx >= 1
    assert any(m["index"] == custom_idx for m in sr.getModelList())
    assert sr.unregisterModel(custom_idx) == 0
    assert not any(m["index"] == custom_idx for m in sr.getModelList())
    assert sr.getModelName(custom_idx) is None
    assert sr.unregisterModel(custom_idx) == -1
    print("[PASS] version, HAS_SYNC_STOP, getModelList routing metadata, unregisterModel")


def test_stateless_decode_raw_and_convert() -> None:
    # Ensure stateless decodeRaw and convert work even while uninitialized
    sr.stop(wait=True)

    # 1. 8-bit RGBA PNG + maxEdge aspect-preserving downscale (landscape & portrait)
    png_rgba_wide = _make_png_bytes(64, 32, bit_depth=8, rgba=True)
    res_full = sr.decodeRaw(png_rgba_wide)
    assert res_full["error"] == "" and res_full["data"] is not None
    assert (res_full["width"], res_full["height"], res_full["channels"]) == (64, 32, 4)
    assert (res_full["origWidth"], res_full["origHeight"], res_full["bitDepth"]) == (64, 32, 8)
    assert res_full["format"] == "png"
    assert len(res_full["data"]) == 64 * 32 * 4

    res_scaled = sr.decodeRaw(png_rgba_wide, maxEdge=16)
    assert res_scaled["error"] == "" and res_scaled["data"] is not None
    assert (res_scaled["width"], res_scaled["height"], res_scaled["channels"]) == (16, 8, 4)
    assert (res_scaled["origWidth"], res_scaled["origHeight"]) == (64, 32)
    assert len(res_scaled["data"]) == 16 * 8 * 4

    png_tall = _make_png_bytes(20, 40, bit_depth=8, rgba=False)
    res_tall = sr.decodeRaw(png_tall, maxEdge=10, autoTransform=False)
    assert res_tall["error"] == "" and res_tall["data"] is not None
    assert (res_tall["width"], res_tall["height"], res_tall["channels"]) == (5, 10, 3)
    assert len(res_tall["data"]) == 5 * 10 * 3

    # 2. 16-bit PNG -> 8-bit raw pixel direct output
    png_16 = _make_png_bytes(16, 12, bit_depth=16, rgba=False)
    res_16 = sr.decodeRaw(png_16)
    assert res_16["error"] == "" and res_16["data"] is not None
    assert (res_16["width"], res_16["height"], res_16["channels"]) == (16, 12, 3)
    assert res_16["bitDepth"] == 16
    assert len(res_16["data"]) == 16 * 12 * 3

    # 3. 16-bit JXL -> 8-bit raw pixel direct output (via stateless convert)
    conv_jxl = sr.convert(png_16, format="jxl", autoTransform=True)
    assert conv_jxl is not None and conv_jxl["data"] is not None
    assert conv_jxl["errorCode"] == "ok"
    res_jxl = sr.decodeRaw(conv_jxl["data"], maxEdge=8)
    assert res_jxl["error"] == "" and res_jxl["data"] is not None
    assert (res_jxl["width"], res_jxl["height"], res_jxl["channels"]) == (8, 6, 3)
    assert (res_jxl["origWidth"], res_jxl["origHeight"]) == (16, 12)
    assert len(res_jxl["data"]) == 8 * 6 * 3

    # 4. Corrupt bytes return structured error dict
    bad = sr.decodeRaw(b"not-an-image")
    assert bad["data"] is None and bad["error"] != ""

    bad_conv = sr.convert(b"not-an-image", format="png")
    assert bad_conv is not None and bad_conv["data"] is None
    assert bad_conv["errorCode"] == "io_error"
    print("[PASS] stateless decodeRaw (8-bit/16-bit/RGBA/JXL/maxEdge) & convert(autoTransform)")


def test_sync_only_mode_error_codes_and_stop_wait_stress(models_dir: str = "") -> None:
    # 1. Sync-only zero-queue-thread initialization
    sr.stop(wait=True)
    sr.init()
    assert sr.setThreadNum(0, 0, 0) == 0
    assert sr.initSet(-1, 2, noDefaultPath=1) == 0

    png_bytes = _make_png_bytes(16, 16, bit_depth=8, rgba=False)
    # Async add() is rejected in zero-queue-thread mode
    assert sr.add(png_bytes, -1, 1, 2.0) == -1

    # Sync process() and processRaw() work cleanly and populate errorCode
    res_ok = sr.process(png_bytes, -1, 2.0, format="png")
    assert res_ok is not None and res_ok["data"] is not None
    assert res_ok["errorCode"] == "ok"

    res_bad_model = sr.process(png_bytes, 999999, 2.0, format="png")
    assert res_bad_model is not None and res_bad_model["data"] is None
    assert res_bad_model["errorCode"] == "model_error"

    # Per-call quality override in process()
    res_q_low = sr.process(png_bytes, -1, 2.0, format="jpg", quality=20)
    res_q_hi = sr.process(png_bytes, -1, 2.0, format="jpg", quality=95)
    assert res_q_low is not None and res_q_low["errorCode"] == "ok"
    assert res_q_hi is not None and res_q_hi["errorCode"] == "ok"
    assert len(res_q_low["data"]) < len(res_q_hi["data"])
    res_q_bad = sr.process(png_bytes, -1, 2.0, format="jpg", quality=0)
    assert res_q_bad is not None and res_q_bad["errorCode"] == "invalid_arg"
    assert sr.process(png_bytes, -1, 2.0, format="jpg", quality=True) is None

    # Register a custom model, then stop(wait=True) must clean non-builtin models
    cidx = sr.registerModel("temp_custom_cleanup", "tmp", 2)
    assert cidx >= 1
    assert sr.stop(wait=True) == 0
    assert not any(m["name"] == "temp_custom_cleanup" for m in sr.getModelList())

    # 2. Concurrent processRaw(-1) vs stop(wait=True) stress test (repeated cycles)
    raw_buf = bytes([128] * (32 * 32 * 3))
    for cycle in range(5):
        sr.init()
        assert sr.setThreadNum(0, 0, 0) == 0
        assert sr.initSet(-1, 2, noDefaultPath=1) == 0

        stop_evt = threading.Event()
        errors = []

        def _worker() -> None:
            while not stop_evt.is_set():
                try:
                    out = sr.processRaw(raw_buf, 32, 32, 3, -1, scale=2.0)
                    if out is not None and out["data"] is not None:
                        assert out["errorCode"] == "ok"
                except Exception as exc:
                    errors.append(exc)
                    break

        threads = [threading.Thread(target=_worker) for _ in range(4)]
        for t in threads:
            t.start()
        time.sleep(0.05)

        if cycle % 2 == 0:
            assert sr.stop(wait=True) == 0
        else:
            # Verify stop(False) followed by stop(True) waits until teardown completes
            assert sr.stop(wait=False) == 0
            assert sr.stop(wait=True) == 0

        stop_evt.set()
        for t in threads:
            t.join(timeout=5.0)
            assert not t.is_alive()
        assert not errors, f"worker errors in cycle {cycle}: {errors}"

    # 3. Optional real-model shared_ptr concurrent teardown stress test
    if models_dir:
        mpath = Path(models_dir)
        assert mpath.is_dir(), f"--models directory not found: {models_dir}"
        sr.init()
        sr.setModelPath(str(mpath))
        sr.setThreadNum(0, 0, 0)
        assert sr.initSet(-1, 2, noDefaultPath=1) == 0

        model_idx = getattr(sr, "MODEL_WAIFU2X_CUNET_UP2X_DENOISE0X", 1)
        stop_evt = threading.Event()
        errors = []

        def _real_worker() -> None:
            while not stop_evt.is_set():
                try:
                    sr.processRaw(raw_buf, 32, 32, 3, model_idx, scale=2.0, tileSize=64)
                except Exception as exc:
                    errors.append(exc)
                    break

        threads = [threading.Thread(target=_real_worker) for _ in range(2)]
        for t in threads:
            t.start()
        time.sleep(0.1)
        assert sr.stop(wait=True) == 0
        stop_evt.set()
        for t in threads:
            t.join(timeout=10.0)
            assert not t.is_alive()
        assert not errors, f"real-model worker errors: {errors}"
        print(f"[PASS] real-model concurrent shared_ptr stop(wait=True) stress ({models_dir})")

    print("[PASS] sync-only mode, errorCode, custom cleanup, and concurrent stop(wait=True) stress")


def main() -> int:
    parser = argparse.ArgumentParser(description="Test sr_vulkan v3.3.0 lifecycle, quality, and decodeRaw")
    parser.add_argument("--models", default="", help="Optional models root directory for real-model stress test")
    args = parser.parse_args()

    test_version_capabilities_and_model_metadata()
    test_stateless_decode_raw_and_convert()
    test_sync_only_mode_error_codes_and_stop_wait_stress(args.models)
    print("ALL test_stop_wait.py CHECKS PASSED")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
