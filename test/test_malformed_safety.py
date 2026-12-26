"""Anti-segfault and malformed/irregular image safety regression tests for sr-vulkan.

Covers:
1. Extreme aspect-ratio resize integer overflow guard (1x65536 -> 65536x1)
2. 14-byte truncated large-canvas GIF bomb (must fail fast without 4.83 GB alloc)
3. 1x1 PNG zlib auxiliary chunk bomb (zTXt/iCCP > 16 MiB chunk limit)
4. Top-down BMP (biHeight < 0) valid decoding & malformed palette BMP (bfOffBits < 54) rejection
5. Malformed/truncated/corrupted fuzz samples across PNG, JPEG, WebP, GIF, APNG, BMP, JXL
6. Abnormal API arguments (huge slices list, NaN/Inf scale, INT_MAX tileSize, invalid raw dims)
7. Irregular SR inputs (1x1, 1x2, 3x3, 5x500, 500x5, 500x32 slender) across all 4 engines
   on both CPU (gpuId=-1) and GPU (if Vulkan device available), including:
   - RealSR CPU multi-tile RGBA (previously segfaulted due to bogus alpha padding offset)
   - RealSR / RealCUGAN CPU small-image BORDER_REFLECT fallback
   - RealESRGAN / RealSR / RealCUGAN GPU preproc shader coordinate clamping
   - RealCUGAN syncgap=3 slender image guard & invalid syncgap CPU safety
"""

import io
import math
import os
import random
import struct
import sys
import time
import unittest
import zlib

from PIL import Image

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)

import sr_vulkan as sr

MODELS_DIR = os.path.join(REPO_ROOT, "models")


def _make_png(w, h, mode="RGB", color=(120, 180, 220)):
    if mode == "RGBA" and len(color) == 3:
        color = (*color, 180)
    im = Image.new(mode, (w, h), color)
    buf = io.BytesIO()
    im.save(buf, format="PNG")
    return buf.getvalue()


def _make_top_down_bmp(w=16, h=16, rgb=(10, 120, 230)):
    row_stride = (w * 3 + 3) & ~3
    pixel_bytes = bytearray()
    bgr = bytes([rgb[2], rgb[1], rgb[0]])
    for _ in range(h):
        row = bgr * w + b"\x00" * (row_stride - w * 3)
        pixel_bytes.extend(row)
    file_size = 54 + len(pixel_bytes)
    header = struct.pack(
        "<2sIHHI IiiHHIIIIII",
        b"BM",
        file_size,
        0,
        0,
        54,
        40,
        w,
        -h,  # top-down BMP (negative height)
        1,
        24,
        0,
        len(pixel_bytes),
        2835,
        2835,
        0,
        0,
    )
    return header + bytes(pixel_bytes)


def _make_malformed_palette_bmp():
    # 8-bit palette BMP with invalid bfOffBits = 0 (< 54) that triggers negative psize in stb_image
    return struct.pack(
        "<2sIHHI IIIHHIIIIII",
        b"BM",
        64,
        0,
        0,
        0,   # invalid bfOffBits < 54
        40,
        4,
        4,
        1,
        8,
        0,
        16,
        2835,
        2835,
        0,
        0,
    ) + b"\x00" * 16


def _make_png_ztxt_bomb(decompressed_mb=32):
    base = _make_png(1, 1, "RGB")
    # Insert a zTXt chunk right after IHDR (byte 33)
    zpayload = b"Comment\x00\x00" + zlib.compress(b"\x00" * (decompressed_mb * 1024 * 1024), level=9)
    chunk_type = b"zTXt"
    crc = zlib.crc32(chunk_type + zpayload) & 0xFFFFFFFF
    ztxt_chunk = struct.pack(">I", len(zpayload)) + chunk_type + zpayload + struct.pack(">I", crc)
    return base[:33] + ztxt_chunk + base[33:]


class TestMalformedCodecSafety(unittest.TestCase):
    def test_extreme_aspect_resize_guard(self):
        # 1x65536 -> 65536x1 would overflow 32-bit ring_buffer_size in stbir__calculate_memory
        tall_png = _make_png(1, 65536, "RGB")
        r = sr.convert(tall_png, "png", width=65536, height=1)
        self.assertIsInstance(r, dict)
        self.assertIsNone(r["data"])
        self.assertEqual(r["errorCode"], "oom")

        r2 = sr.decodeRaw(tall_png, maxWidth=65536, maxHeight=1)
        # decodeRaw keeps aspect ratio so 1x65536 stays 1x1 (safe)
        self.assertIsInstance(r2, dict)

        # Normal large resize still succeeds
        normal_png = _make_png(256, 256, "RGBA")
        r_ok = sr.convert(normal_png, "png", width=64, height=64)
        self.assertEqual(r_ok["errorCode"], "ok")
        self.assertIsNotNone(r_ok["data"])

    def test_truncated_large_canvas_gif_bomb_fails_fast(self):
        # 14-byte truncated GIF declaring 23170x23170 (previously allocated 4.83 GB!)
        gif_bomb = b"GIF89a" + struct.pack("<HHBBB", 23170, 23170, 0, 0, 0) + b"\x00"
        t0 = time.perf_counter()
        r = sr.convert(gif_bomb, "png")
        dt = time.perf_counter() - t0
        self.assertIsInstance(r, dict)
        self.assertIsNone(r["data"])
        self.assertLess(dt, 1.0, f"truncated GIF took too long ({dt:.2f}s)")

        r_raw = sr.decodeRaw(gif_bomb)
        self.assertIsNone(r_raw["data"])

        p = sr.probe(gif_bomb)
        self.assertNotEqual(p["errorCode"], "ok")

    def test_png_ztxt_chunk_bomb_does_not_oom(self):
        bomb_png = _make_png_ztxt_bomb(decompressed_mb=32)
        t0 = time.perf_counter()
        r = sr.convert(bomb_png, "png")
        dt = time.perf_counter() - t0
        self.assertLess(dt, 3.0)
        # Either rejected cleanly by chunk limit or safely handled by fallback without crash
        self.assertIsInstance(r, dict)

    def test_top_down_and_malformed_bmp(self):
        td_bmp = _make_top_down_bmp(16, 16, (10, 120, 230))
        r = sr.convert(td_bmp, "png")
        self.assertEqual(r["errorCode"], "ok", f"top-down BMP failed: {r}")
        self.assertIsNotNone(r["data"])
        im = Image.open(io.BytesIO(r["data"]))
        self.assertEqual(im.size, (16, 16))
        self.assertEqual(im.getpixel((0, 0)), (10, 120, 230))

        bad_bmp = _make_malformed_palette_bmp()
        r_bad = sr.convert(bad_bmp, "png")
        self.assertIsInstance(r_bad, dict)
        self.assertIsNone(r_bad["data"])

    def test_convert_slices_huge_sequence_guard(self):
        png = _make_png(16, 16, "RGB")
        # Length > SR_MAX_DECODE_DIM (65536) must be rejected cleanly before reserve/OOM
        r = sr.convertSlices(png, [0] * 70000, format="png")
        self.assertTrue(r is None or (isinstance(r, dict) and r["data"] is None))

    def test_malformed_fuzz_never_crashes(self):
        rng = random.Random(20261226)
        seeds = []
        for fmt in ("PNG", "JPEG", "WEBP", "BMP", "GIF"):
            im = Image.new("RGBA" if fmt in ("PNG", "WEBP") else "RGB", (24, 16), (90, 140, 210, 200))
            b = io.BytesIO()
            im.save(b, format=fmt)
            seeds.append(b.getvalue())

        # Also add JXL and APNG
        seeds.append(sr.convert(seeds[0], "jxl")["data"])
        f1 = Image.new("RGBA", (16, 16), (255, 0, 0, 255))
        f2 = Image.new("RGBA", (16, 16), (0, 255, 0, 255))
        b = io.BytesIO()
        f1.save(b, format="GIF", save_all=True, append_images=[f2], duration=[50, 50], loop=0)
        gif_ani = b.getvalue()
        seeds.append(gif_ani)
        seeds.append(sr.convert(gif_ani, "apng")["data"])
        seeds.append(sr.convert(gif_ani, "webp")["data"])

        for seed in seeds:
            # Truncations at key offsets
            for cut in (1, 2, 4, 8, 12, 16, 24, 33, 54, len(seed) // 3, len(seed) // 2, len(seed) - 1):
                if 0 < cut < len(seed):
                    sample = seed[:cut]
                    sr.probe(sample)
                    sr.convert(sample, "png")
                    sr.decodeRaw(sample)
            # Random bit flips
            for _ in range(8):
                mut = bytearray(seed)
                for _ in range(rng.randint(1, 6)):
                    idx = rng.randrange(len(mut))
                    mut[idx] ^= rng.randint(1, 255)
                sample = bytes(mut)
                sr.probe(sample)
                sr.convert(sample, "png")
                sr.decodeRaw(sample)
                dec = sr.AnimDecoder(sample)
                try:
                    for _ in range(3):
                        fr = dec.nextFrame()
                        if fr is None or fr.get("eof") or fr.get("errorCode") != "ok":
                            break
                finally:
                    dec.close()


class TestIrregularSrEngineSafety(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        if not os.path.isdir(MODELS_DIR):
            raise unittest.SkipTest("models directory not found")

    def _run_engine_suite(self, gpu_id):
        sr.stop(True)
        self.assertGreaterEqual(sr.init(), 0)
        try:
            sr.setModelPath(MODELS_DIR)
            self.assertEqual(sr.initSet(gpu_id, 2 if gpu_id == -1 else 0), 0)

            # 1. Invalid parameter guards (NaN / Inf scale, INT_MAX tileSize, oversized raw)
            small_png = _make_png(8, 8, "RGB")
            self.assertIsNone(sr.process(small_png, sr.MODEL_WAIFU2X_ANIME_UP2X, float("nan"), "png"))
            self.assertIsNone(sr.process(small_png, sr.MODEL_WAIFU2X_ANIME_UP2X, float("inf"), "png"))
            self.assertEqual(sr.add(small_png, sr.MODEL_WAIFU2X_ANIME_UP2X, 1, float("nan")), -1)
            self.assertEqual(sr.add(small_png, sr.MODEL_WAIFU2X_ANIME_UP2X, 2, float("inf")), -1)

            # Huge raw width (> SR_MAX_DECODE_DIM) rejected cleanly
            huge_raw = b"\x00" * (70000 * 1 * 3)
            self.assertIsNone(sr.processRaw(huge_raw, 70000, 1, 3, -1, outWidth=16, outHeight=1))

            # INT_MAX tileSize must clamp safely without int overflow
            r_tile = sr.process(small_png, sr.MODEL_WAIFU2X_ANIME_UP2X, 2.0, "png", tileSize=2147483647)
            self.assertIsNotNone(r_tile)
            self.assertEqual(r_tile["errorCode"], "ok", r_tile)
            self.assertEqual((r_tile["outWidth"], r_tile["outHeight"]), (16, 16))

            # 2. Tiny images (<= prepadding) across all 4 engines (RGB + RGBA, normal + TTA)
            tiny_shapes = [(1, 1, "RGB"), (1, 1, "RGBA"), (1, 3, "RGB"), (3, 1, "RGBA"), (5, 5, "RGBA")]
            models_to_test = [
                ("waifu2x", sr.MODEL_WAIFU2X_ANIME_UP2X, 2),
                ("waifu2x_tta", sr.MODEL_WAIFU2X_ANIME_UP2X_TTA, 2),
                ("realcugan", sr.MODEL_REALCUGAN_SE_UP2X, 2),
                ("realcugan_tta", sr.MODEL_REALCUGAN_SE_UP2X_TTA, 2),
                ("realsr", sr.MODEL_REALSR_DF2K_UP4X, 4),
                ("realsr_tta", sr.MODEL_REALSR_DF2K_UP4X_TTA, 4),
                ("realesrgan", sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X, 2),
                ("realesrgan_tta", sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X_TTA, 2),
            ]
            for mname, mid, scale in models_to_test:
                for w, h, mode in tiny_shapes:
                    # Skip slow 4x TTA on 5x5 CPU to keep suite fast; 1x1 & 1x3 already hit all bounds
                    if gpu_id == -1 and mname == "realsr_tta" and (w, h) == (5, 5):
                        continue
                    buf = _make_png(w, h, mode)
                    res = sr.process(buf, mid, float(scale), "png")
                    self.assertIsNotNone(res, f"gpu={gpu_id} {mname} {w}x{h} {mode} returned None")
                    self.assertEqual(res["errorCode"], "ok", f"gpu={gpu_id} {mname} {w}x{h} {mode}: {res}")
                    self.assertEqual((res["outWidth"], res["outHeight"]), (w * scale, h * scale))

            # 3. RealSR multi-tile RGBA (previously segfaulted on CPU due to alpha offset bug)
            multi_rgba = _make_png(48, 48, "RGBA", (40, 120, 200, 177))
            for mid in (sr.MODEL_REALSR_DF2K_UP4X, sr.MODEL_REALSR_DF2K_UP4X_TTA):
                res = sr.process(multi_rgba, mid, 4.0, "png", tileSize=24)
                self.assertIsNotNone(res)
                self.assertEqual(res["errorCode"], "ok", f"gpu={gpu_id} realsr multi-tile RGBA: {res}")
                self.assertEqual((res["outWidth"], res["outHeight"]), (192, 192))
                out_im = Image.open(io.BytesIO(res["data"]))
                self.assertEqual(out_im.mode, "RGBA")
                # Check bottom-right tile alpha wasn't corrupted/OOB
                self.assertAlmostEqual(out_im.getpixel((184, 184))[3], 177, delta=10)

            # 4. RealCUGAN syncgap=3 slender image guard (160x16 & 16x160 with tileSize=64)
            sr.setRealcuganSyncgap(3)
            for w, h in ((160, 16), (16, 160)):
                slender = _make_png(w, h, "RGB")
                res = sr.process(slender, sr.MODEL_REALCUGAN_SE_UP2X, 2.0, "png", tileSize=64)
                self.assertIsNotNone(res)
                self.assertEqual(res["errorCode"], "ok", f"gpu={gpu_id} realcugan syncgap=3 {w}x{h}: {res}")
                self.assertEqual((res["outWidth"], res["outHeight"]), (w * 2, h * 2))

            # 5. RealCUGAN invalid syncgap on CPU must not fall through to null vkdev
            sr.setRealcuganSyncgap(99)
            res = sr.process(_make_png(40, 40, "RGB"), sr.MODEL_REALCUGAN_SE_UP2X, 2.0, "png", tileSize=16)
            self.assertIsNotNone(res)
            self.assertEqual(res["errorCode"], "ok", f"gpu={gpu_id} realcugan syncgap=99: {res}")
            sr.setRealcuganSyncgap(0)
        finally:
            sr.stop(True)

    def test_cpu_irregular_sr_safety(self):
        self._run_engine_suite(-1)

    def test_gpu_irregular_sr_safety(self):
        sr.stop(True)
        if sr.init() < 0:
            self.skipTest("sr.init() failed")
        try:
            gpus = sr.getGpuInfo()
        finally:
            sr.stop(True)
        if not gpus:
            self.skipTest("No Vulkan GPU available")
        self._run_engine_suite(0)


if __name__ == "__main__":
    unittest.main(verbosity=2)
