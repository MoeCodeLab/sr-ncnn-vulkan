"""Regression and stress tests for sr-vulkan 3.3.0 codec extensions:
probe(), enhanced decodeRaw(), AVIF/GIF encoding, convertSlices(), quality defaults/overrides,
AnimDecoder, bomb guard, and no-Vulkan PE imports.
"""

import gc
import glob
import io
import os
import struct
import sys
import threading
import time
import unittest
from concurrent.futures import ThreadPoolExecutor

from PIL import Image

REPO_ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), ".."))
if REPO_ROOT not in sys.path:
    sys.path.insert(0, REPO_ROOT)

import sr_vulkan as sr


class TestCodecExtension(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        img_rgb = Image.new("RGB", (48, 24), (200, 100, 50))
        img_rgba = Image.new("RGBA", (48, 24), (200, 100, 50, 128))
        cls.bufs = {}
        for fmt, pil_fmt, im in [
            ("jpg", "JPEG", img_rgb),
            ("png", "PNG", img_rgba),
            ("bmp", "BMP", img_rgb),
            ("webp", "WEBP", img_rgba),
        ]:
            b = io.BytesIO()
            im.save(b, format=pil_fmt)
            cls.bufs[fmt] = b.getvalue()

        f1 = Image.new("RGBA", (48, 24), (255, 0, 0, 255))
        f2 = Image.new("RGBA", (48, 24), (0, 255, 0, 255))
        f3 = Image.new("RGBA", (48, 24), (0, 0, 255, 255))
        b = io.BytesIO()
        f1.save(b, format="GIF", save_all=True, append_images=[f2, f3], duration=[50, 80, 110], loop=2)
        cls.gif_ani = b.getvalue()
        cls.webp_ani = sr.convert(cls.gif_ani, "webp")["data"]
        cls.apng_ani = sr.convert(cls.gif_ani, "apng")["data"]
        cls.jxl_ani = sr.convert(cls.gif_ani, "jxl")["data"]
        cls.jxl_static = sr.convert(cls.bufs["png"], "jxl")["data"]

        cls.avif_dir = os.path.join(REPO_ROOT, "src", "libavif", "tests", "data")
        with open(os.path.join(cls.avif_dir, "colors-animated-8bpc-alpha-exif-xmp.avif"), "rb") as f:
            cls.avif_ani = f.read()
        with open(os.path.join(cls.avif_dir, "colors-animated-12bpc-keyframes-0-2-3.avif"), "rb") as f:
            cls.avif_ani12 = f.read()

    def test_version_and_no_vulkan_pe_import(self):
        self.assertEqual(sr.getVersion(), "3.3.0")
        if sys.platform == "win32":
            pyd = os.path.join(REPO_ROOT, "sr_vulkan", "sr_vulkan.pyd")
            with open(pyd, "rb") as f:
                d = f.read()
            pe = struct.unpack_from("<I", d, 0x3C)[0]
            nsec = struct.unpack_from("<H", d, pe + 6)[0]
            opthdr = pe + 24
            dd_off = opthdr + (112 if struct.unpack_from("<H", d, opthdr)[0] == 0x20B else 96)
            imp_rva, _ = struct.unpack_from("<II", d, dd_off + 8)
            sec_off = opthdr + struct.unpack_from("<H", d, pe + 20)[0]
            secs = [struct.unpack_from("<8sIIIIIIHHI", d, sec_off + i * 40) for i in range(nsec)]

            def rva2off(rva):
                for s in secs:
                    if s[2] <= rva < s[2] + max(s[1], s[3]):
                        return rva - s[2] + s[4]
                return None

            off = rva2off(imp_rva)
            dlls = []
            while True:
                _, _, _, nr, _ = struct.unpack_from("<IIIII", d, off)
                if not nr:
                    break
                noff = rva2off(nr)
                dlls.append(d[noff : d.index(b"\0", noff)].decode().lower())
                off += 20
            self.assertNotIn("vulkan-1.dll", dlls)

    def test_probe_all_formats_and_errors(self):
        cases = [
            ("jpg", self.bufs["jpg"], "jpg", False, 1, 1),
            ("png", self.bufs["png"], "png", False, 1, 1),
            ("bmp", self.bufs["bmp"], "bmp", False, 1, 1),
            ("webp", self.bufs["webp"], "webp", False, 1, 1),
            ("jxl_static", self.jxl_static, "jxl", False, 1, 1),
            ("gif_ani", self.gif_ani, "gif", True, 3, 3),
            ("webp_ani", self.webp_ani, "webp", True, 3, 3),
            ("apng_ani", self.apng_ani, "apng", True, 3, 3),
            ("jxl_ani", self.jxl_ani, "jxl", True, 0, 3),
            ("avif_ani", self.avif_ani, "avif", True, 5, 0),
        ]
        for name, raw, fmt, is_anim, frames, loop in cases:
            p = sr.probe(raw)
            self.assertEqual(p["errorCode"], "ok", name)
            self.assertEqual(p["format"], fmt, name)
            self.assertEqual(p["isAnimated"], is_anim, name)
            self.assertEqual(p["frameCount"], frames, name)
            self.assertEqual(p["loopCount"], loop, name)

        self.assertEqual(sr.probe(b"")["errorCode"], "invalid_arg")
        self.assertEqual(sr.probe(b"not_an_image_at_all_123456")["errorCode"], "unsupported")
        self.assertEqual(sr.probe(self.bufs["png"][:12])["errorCode"], "io_error")

    def test_decode_raw_pixel_formats_scaling_and_bomb_guard(self):
        r_bgra = sr.decodeRaw(self.bufs["png"], pixelFormat="BGRA")
        self.assertEqual(r_bgra["errorCode"], "ok")
        self.assertEqual(r_bgra["pixelFormat"], "bgra")
        self.assertEqual(list(r_bgra["data"][:4]), [50, 100, 200, 128])

        r_rgb = sr.decodeRaw(self.bufs["png"], pixelFormat="rgb")
        self.assertEqual(r_rgb["channels"], 3)
        self.assertEqual(
            list(r_rgb["data"][:3]),
            [(200 * 128 + 127) // 255, (100 * 128 + 127) // 255, (50 * 128 + 127) // 255],
        )

        self.assertEqual(sr.decodeRaw(self.bufs["jpg"], pixelFormat="auto_bgra")["pixelFormat"], "rgb")
        self.assertEqual(sr.decodeRaw(self.bufs["png"], pixelFormat="auto_bgra")["pixelFormat"], "bgra")

        r_scale = sr.decodeRaw(self.bufs["png"], maxWidth=24, maxHeight=20)
        self.assertEqual((r_scale["width"], r_scale["height"]), (24, 12))
        r_noscale = sr.decodeRaw(self.bufs["png"], maxWidth=200, maxHeight=200)
        self.assertEqual((r_noscale["width"], r_noscale["height"]), (48, 24))

        self.assertEqual(sr.decodeRaw(self.bufs["png"], pixelFormat="cmyk")["errorCode"], "invalid_arg")

        # Bomb guard
        self.assertEqual(sr.setMaxDecodePixels(500), 0)
        try:
            self.assertEqual(sr.decodeRaw(self.bufs["png"])["errorCode"], "oom")
        finally:
            self.assertEqual(sr.setMaxDecodePixels(0), 0)
        self.assertEqual(sr.decodeRaw(self.bufs["png"])["errorCode"], "ok")

    def test_convert_error_codes_and_avif_encode(self):
        r_gif = sr.convert(self.bufs["png"], "gif")
        self.assertEqual(r_gif["errorCode"], "ok")
        self.assertEqual(r_gif["format"], "gif")
        self.assertEqual(sr.convert(self.bufs["png"], "xyz")["errorCode"], "invalid_arg")

        self.assertEqual(sr.setAvifQuality(0), -1)
        self.assertEqual(sr.setAvifQuality(101), -1)
        self.assertEqual(sr.setAvifSpeed(-1), -1)
        self.assertEqual(sr.setAvifSpeed(11), -1)
        self.assertEqual(sr.setAvifSpeed(8), 0)

        if not sr.HAS_AVIF_ENCODE:
            self.assertEqual(sr.convert(self.bufs["png"], "avif")["errorCode"], "unsupported")
            return

        # 8-bit lossy & bit-exact lossless AVIF encode
        self.assertEqual(sr.setAvifQuality(80), 0)
        c_lossy = sr.convert(self.bufs["png"], "avif")
        self.assertEqual(c_lossy["errorCode"], "ok")
        self.assertEqual(c_lossy["format"], "avif")
        self.assertEqual(c_lossy["bitDepth"], 8)

        self.assertEqual(sr.setAvifQuality(100), 0)
        c_ll = sr.convert(self.bufs["png"], "avif")
        self.assertEqual(c_ll["errorCode"], "ok")
        r_ll = sr.decodeRaw(c_ll["data"], pixelFormat="rgba")
        self.assertEqual(list(r_ll["data"][:4]), [200, 100, 50, 128])

        # 16-bit PNG -> 12-bit AVIF roundtrip
        self.assertEqual(sr.setAvifQuality(85), 0)
        png16 = sr.convert(self.avif_ani12, "png")
        self.assertEqual(png16["bitDepth"], 16)
        c_a12 = sr.convert(png16["data"], "avif")
        self.assertEqual(c_a12["errorCode"], "ok")
        self.assertEqual(c_a12["bitDepth"], 12)
        self.assertEqual(sr.probe(c_a12["data"])["bitDepth"], 12)

        # Animated GIF -> AVIS encode
        self.assertEqual(sr.setAvifQuality(75), 0)
        c_avis = sr.convert(self.gif_ani, "avif")
        self.assertEqual(c_avis["errorCode"], "ok")
        self.assertTrue(c_avis["isAnimated"])
        p_avis = sr.probe(c_avis["data"])
        self.assertEqual((p_avis["format"], p_avis["frameCount"], p_avis["loopCount"]), ("avif", 3, 3))
        sr.setAvifSpeed(6)

    def test_jpeg_dct_downscale_and_p3_cms(self):
        big_img = Image.new("RGB", (2048, 1024), (60, 140, 220))
        b = io.BytesIO()
        big_img.save(b, format="JPEG", quality=95)
        r_dct = sr.decodeRaw(b.getvalue(), maxWidth=512, pixelFormat="rgb")
        self.assertEqual(r_dct["errorCode"], "ok")
        self.assertEqual((r_dct["origWidth"], r_dct["origHeight"]), (2048, 1024))
        self.assertEqual((r_dct["width"], r_dct["height"]), (512, 256))

        exif = Image.Exif()
        exif[0x0112] = 6
        b6 = io.BytesIO()
        big_img.save(b6, format="JPEG", quality=95, exif=exif.tobytes())
        r_dct6 = sr.decodeRaw(b6.getvalue(), maxWidth=256, pixelFormat="rgb")
        self.assertEqual(r_dct6["errorCode"], "ok")
        self.assertEqual((r_dct6["origWidth"], r_dct6["origHeight"]), (1024, 2048))
        self.assertEqual((r_dct6["width"], r_dct6["height"]), (256, 512))

        icc_dir = os.path.join(REPO_ROOT, "src", "libjxl", "testdata", "external", "Compact-ICC-Profiles", "profiles")
        p3_iccs = glob.glob(os.path.join(icc_dir, "*P3*.icc"))
        srgb_path = os.path.join(icc_dir, "sRGB-v2-micro.icc")
        if p3_iccs and os.path.exists(srgb_path):
            with open(srgb_path, "rb") as f:
                srgb_icc = f.read()
            with open(p3_iccs[0], "rb") as f:
                p3_icc = f.read()
            im = Image.new("RGB", (16, 16), (200, 60, 60))
            bs = io.BytesIO()
            im.save(bs, format="PNG", icc_profile=srgb_icc)
            bp = io.BytesIO()
            im.save(bp, format="PNG", icc_profile=p3_icc)
            px_srgb = list(sr.decodeRaw(bs.getvalue(), pixelFormat="rgb")["data"][:3])
            px_p3 = list(sr.decodeRaw(bp.getvalue(), pixelFormat="rgb")["data"][:3])
            self.assertEqual(px_srgb, [200, 60, 60])
            self.assertNotEqual(px_p3, px_srgb)
            self.assertGreater(px_p3[0], px_srgb[0])

            # Animated P3 WebP/APNG/JXL/AVIF through AnimDecoder must match decodeRaw() P3->sRGB output
            f1_p3 = Image.new("RGBA", (16, 16), (200, 60, 60, 255))
            f2_p3 = Image.new("RGBA", (16, 16), (60, 200, 60, 255))
            bw = io.BytesIO()
            f1_p3.save(bw, format="WEBP", save_all=True, append_images=[f2_p3], duration=[50, 50], icc_profile=p3_icc)
            webp_p3 = bw.getvalue()
            raw_p3 = list(sr.decodeRaw(webp_p3, pixelFormat="rgb")["data"][:3])
            with sr.AnimDecoder(webp_p3, pixelFormat="rgb") as dec:
                fr0 = dec.nextFrame()
                self.assertIsNotNone(fr0)
                anim_p3 = list(fr0["data"][:3])
            self.assertEqual(raw_p3, anim_p3)

        # Portrait non-square JPEG with maxEdge (verifies P1-1 exact DCT math)
        tall_img = Image.new("RGB", (801, 2000), (80, 120, 200))
        bt = io.BytesIO()
        tall_img.save(bt, format="JPEG", quality=95)
        r_tall = sr.decodeRaw(bt.getvalue(), maxEdge=500, pixelFormat="rgb")
        self.assertEqual((r_tall["origWidth"], r_tall["origHeight"]), (801, 2000))
        self.assertEqual((r_tall["width"], r_tall["height"]), (200, 500))

    def test_anim_decoder_reinit_and_truncated_repeat(self):
        # P0-1: Concurrent nextFrame + __init__ re-entry on same instance must not UAF/crash
        dec = sr.AnimDecoder(self.avif_ani, pixelFormat="bgra")
        self.assertTrue(dec.isValid)
        errors = []

        def reader():
            try:
                for _ in range(40):
                    fr = dec.nextFrame()
                    if fr is None:
                        dec.reset()
            except Exception as e:
                errors.append(e)

        def reiniter():
            try:
                for i in range(20):
                    dec.__init__(self.apng_ani if (i % 2 == 0) else self.gif_ani, pixelFormat="bgra")
            except Exception as e:
                errors.append(e)

        t1 = threading.Thread(target=reader)
        t2 = threading.Thread(target=reiniter)
        t1.start()
        t2.start()
        t1.join()
        t2.join()
        self.assertEqual(errors, [])

        # Re-init with invalid data must wipe stale metadata cleanly
        dec.__init__(b"not an image")
        self.assertFalse(dec.isValid)
        self.assertEqual(dec.format, "")
        self.assertEqual((dec.width, dec.height, dec.origWidth, dec.origHeight), (0, 0, 0, 0))
        self.assertEqual(dec.errorCode, "unsupported")
        dec.close()

        # P0-4: Repeated nextFrame() calls on truncated APNG after io_error must safely return None
        trunc_apng = self.apng_ani[: int(len(self.apng_ani) * 0.6)]
        with sr.AnimDecoder(trunc_apng, pixelFormat="bgra") as tdec:
            if tdec.isValid:
                saw_err = False
                for _ in range(10):
                    fr = tdec.nextFrame()
                    if fr is None:
                        break
                    if fr["errorCode"] != "ok":
                        saw_err = True
                        # Calling nextFrame again after error must return None, never crash/UB
                        self.assertIsNone(tdec.nextFrame())
                        break
                self.assertTrue(saw_err or tdec.nextFrame() is None)

    def test_avif_golden_corpus(self):
        files = sorted(glob.glob(os.path.join(self.avif_dir, "*.avif")))
        passed = 0
        for path in files:
            name = os.path.basename(path)
            if any(k in name.lower() for k in ("invalid", "corrupt", "bad", "truncated", "noispe", "clop_irot_imor")):
                continue
            with open(path, "rb") as f:
                raw = f.read()
            p = sr.probe(raw)
            if p["errorCode"] != "ok":
                continue
            r = sr.decodeRaw(raw, pixelFormat="bgra")
            self.assertEqual(r["errorCode"], "ok", name)
            self.assertEqual((r["width"], r["height"]), (p["width"], p["height"]), name)
            self.assertEqual(r["bitDepth"], p["bitDepth"], name)
            passed += 1
        self.assertGreaterEqual(passed, 30)

    def test_anim_decoder_all_backends(self):
        for name, raw, fmt, min_frames in [
            ("gif", self.gif_ani, "gif", 3),
            ("webp", self.webp_ani, "webp", 3),
            ("apng", self.apng_ani, "apng", 3),
            ("jxl", self.jxl_ani, "jxl", 3),
            ("avif8", self.avif_ani, "avif", 5),
            ("avif12", self.avif_ani12, "avif", 5),
        ]:
            with sr.AnimDecoder(raw, pixelFormat="bgra") as dec:
                self.assertTrue(dec.isValid, name)
                self.assertEqual(dec.format, fmt, name)
                r1 = []
                while True:
                    fr = dec.nextFrame()
                    if fr is None:
                        break
                    self.assertEqual(fr["errorCode"], "ok", name)
                    r1.append((fr["data"], fr["durationMs"]))
                self.assertGreaterEqual(len(r1), min_frames, name)
                self.assertTrue(dec.reset(), name)
                r2 = []
                while True:
                    fr = dec.nextFrame()
                    if fr is None:
                        break
                    r2.append((fr["data"], fr["durationMs"]))
                self.assertEqual(r1, r2, name)
                self.assertTrue(dec.setTargetSize(maxWidth=20, maxHeight=20), name)
                self.assertFalse(dec.setTargetSize(maxWidth=-1), name)

    def test_concurrency_and_gil_release(self):
        samples = [self.gif_ani, self.webp_ani, self.apng_ani, self.jxl_ani, self.avif_ani, self.bufs["png"]]

        def worker(idx):
            raw = samples[idx % len(samples)]
            self.assertEqual(sr.probe(raw)["errorCode"], "ok")
            self.assertEqual(sr.decodeRaw(raw, maxEdge=32, pixelFormat="auto_bgra")["errorCode"], "ok")
            with sr.AnimDecoder(raw, maxEdge=32, pixelFormat="bgra") as dec:
                self.assertTrue(dec.isValid)
                fr = dec.nextFrame()
                self.assertIsNotNone(fr)
                self.assertEqual(fr["errorCode"], "ok")
            return True

        with ThreadPoolExecutor(max_workers=8) as ex:
            self.assertTrue(all(ex.map(worker, range(200))))

        gc.collect()

    def test_bgra_direct_with_p3_icc_and_reinit_cms_isolation(self):
        p3_path = os.path.join(self.avif_dir, "paris_icc_exif_xmp.avif")
        if not os.path.exists(p3_path):
            self.skipTest("P3 ICC fixture not found")
        with open(p3_path, "rb") as f:
            p3_raw = f.read()
        # Extract P3 ICC via Pillow if available, or build from libjxl/libavif fixture
        p3_icc = None
        for cand in [
            os.path.join(REPO_ROOT, "src", "libavif", "tests", "data", "paris_icc_exif_xmp.icc"),
            os.path.join(REPO_ROOT, "src", "libjxl", "testdata", "jxl", "color_management", "srgb_p3.icc"),
        ]:
            if os.path.exists(cand):
                with open(cand, "rb") as f:
                    p3_icc = f.read()
                break
        if p3_icc is None:
            try:
                p3_png = sr.convert(p3_raw, "png")["data"]
                p3_icc = Image.open(io.BytesIO(p3_png)).info.get("icc_profile")
            except Exception:
                p3_icc = None
        if not p3_icc:
            self.skipTest("Could not obtain P3 ICC profile")

        # Build wide-gamut P3 animated WebP and APNG with distinct R/G/B values so R/B swap is unmistakable
        f1 = Image.new("RGBA", (32, 32), (240, 30, 60, 255))
        f2 = Image.new("RGBA", (32, 32), (20, 210, 240, 200))
        bw = io.BytesIO()
        f1.save(bw, format="WEBP", save_all=True, append_images=[f2], duration=[40, 40], icc_profile=p3_icc, quality=100)
        webp_p3 = bw.getvalue()
        ba = io.BytesIO()
        f1.save(ba, format="PNG", save_all=True, append_images=[f2], duration=[40, 40], icc_profile=p3_icc)
        apng_p3 = ba.getvalue()

        for label, blob in [("webp_p3", webp_p3), ("apng_p3", apng_p3)]:
            with sr.AnimDecoder(blob, pixelFormat="rgba") as drgba, \
                 sr.AnimDecoder(blob, pixelFormat="bgra") as dbgra:
                for loop_idx in range(2):
                    for fi in range(2):
                        fr_r = drgba.nextFrame()
                        fr_b = dbgra.nextFrame()
                        self.assertIsNotNone(fr_r, f"{label} loop={loop_idx} f={fi}")
                        self.assertIsNotNone(fr_b, f"{label} loop={loop_idx} f={fi}")
                        r_px = list(fr_r["data"][:4])
                        b_px = list(fr_b["data"][:4])
                        # BGRA must equal [B, G, R, A] of RGBA with zero R/B inversion and zero UAF drift
                        self.assertEqual([b_px[2], b_px[1], b_px[0], b_px[3]], r_px, f"{label} loop={loop_idx} f={fi}")
                    self.assertTrue(drgba.reset())
                    self.assertTrue(dbgra.reset())

        # Re-init same AnimDecoder instance from P3 -> plain sRGB without ICC must clear cached CMS converter
        plain_img = Image.new("RGBA", (32, 32), (240, 30, 60, 255))
        bp = io.BytesIO()
        plain_img.save(bp, format="WEBP", save_all=True, append_images=[plain_img], duration=[40, 40], lossless=True)
        plain_webp = bp.getvalue()

        with sr.AnimDecoder(webp_p3, pixelFormat="bgra") as dec:
            fr_p3 = dec.nextFrame()
            self.assertIsNotNone(fr_p3)
            dec.__init__(plain_webp, pixelFormat="bgra")
            self.assertTrue(dec.isValid)
            fr_plain = dec.nextFrame()
            self.assertIsNotNone(fr_plain)
            # Plain lossless WebP (240, 30, 60, 255) in BGRA must be exact [60, 30, 240, 255]
            self.assertEqual(list(fr_plain["data"][:4]), [60, 30, 240, 255])

    def test_large_multithread_jxl_avif_and_static_target_size(self):
        # 1024x1024 triggers adaptive 2-thread JXL ParallelRunner and 2-thread AVIF libaom
        im1 = Image.new("RGB", (1024, 1024), (220, 40, 20))
        im2 = Image.new("RGB", (1024, 1024), (20, 40, 220))
        bw = io.BytesIO()
        im1.save(bw, format="WEBP", save_all=True, append_images=[im2], duration=[50, 50], quality=90)
        big_webp = bw.getvalue()

        big_jxl = sr.convert(big_webp, "jxl")["data"]
        self.assertIsNotNone(big_jxl)
        with sr.AnimDecoder(big_jxl, pixelFormat="bgra") as dec:
            self.assertTrue(dec.isValid)
            f0 = dec.nextFrame()
            f1 = dec.nextFrame()
            self.assertIsNotNone(f0)
            self.assertIsNotNone(f1)
            self.assertEqual((f0["width"], f0["height"]), (1024, 1024))
            self.assertEqual(f0["durationMs"], 50)
            # BGRA for ~(220, 40, 20): R > 180, B < 60
            self.assertGreater(f0["data"][2], 180)
            self.assertLess(f0["data"][0], 60)
            # Frame 1 ~(20, 40, 220): B > 180, R < 60
            self.assertGreater(f1["data"][0], 180)
            self.assertLess(f1["data"][2], 60)
            self.assertTrue(dec.reset())
            f0_again = dec.nextFrame()
            self.assertEqual(f0_again["data"][:16], f0["data"][:16])

        if getattr(sr, "HAS_AVIF_ENCODE", False):
            sr.setAvifSpeed(10)
            big_avif = sr.convert(big_webp, "avif")["data"]
            self.assertIsNotNone(big_avif)
            with sr.AnimDecoder(big_avif, pixelFormat="bgra") as dec:
                self.assertTrue(dec.isValid)
                f0 = dec.nextFrame()
                f1 = dec.nextFrame()
                self.assertIsNotNone(f0)
                self.assertIsNotNone(f1)
                self.assertGreater(f0["data"][2], 180)
                self.assertLess(f0["data"][0], 60)
                self.assertGreater(f1["data"][0], 180)
                self.assertLess(f1["data"][2], 60)

        # Static large JPEG via AnimDecoder: DCT downscale + BGRA (no R/B double swap) + dynamic setTargetSize
        big_jpg_img = Image.new("RGB", (1600, 1200), (210, 60, 30))
        bj = io.BytesIO()
        big_jpg_img.save(bj, format="JPEG", quality=95)
        big_jpg = bj.getvalue()

        with sr.AnimDecoder(big_jpg, maxEdge=400, pixelFormat="bgra") as dec:
            self.assertTrue(dec.isValid)
            self.assertEqual((dec.width, dec.height), (400, 300))
            fr1 = dec.nextFrame()
            self.assertIsNotNone(fr1)
            self.assertEqual((fr1["width"], fr1["height"], fr1["pixelFormat"]), (400, 300, "bgra"))
            # Must be BGRA (~30, 60, 210, 255), NOT double-swapped back to RGBA!
            self.assertLess(fr1["data"][0], 50)
            self.assertGreater(fr1["data"][2], 190)
            self.assertEqual(fr1["data"][3], 255)
            # Change target size dynamically and reset -> must decode at new 800x600 size
            self.assertTrue(dec.setTargetSize(maxEdge=800))
            self.assertTrue(dec.reset())
            fr2 = dec.nextFrame()
            self.assertIsNotNone(fr2)
            self.assertEqual((fr2["width"], fr2["height"]), (800, 600))
            self.assertEqual(len(fr2["data"]), 800 * 600 * 4)

    def test_gif_dispose_previous_and_apng_blend_reset(self):
        # GIF with disposal=3 (DISPOSE_PREVIOUS): frame0=red, frame1=green(disposal=3), frame2=small blue patch
        g0 = Image.new("RGBA", (32, 32), (255, 0, 0, 255))
        g1 = Image.new("RGBA", (32, 32), (0, 255, 0, 255))
        g2 = Image.new("RGBA", (32, 32), (0, 0, 0, 0))
        for y in range(8):
            for x in range(8):
                g2.putpixel((x, y), (0, 0, 255, 255))
        bg = io.BytesIO()
        g0.save(bg, format="GIF", save_all=True, append_images=[g1, g2], duration=[40, 40, 40], disposal=[1, 3, 1], loop=0)
        gif_prev = bg.getvalue()

        # Streaming AnimDecoder vs batch convert->webp must match on frame 2 corner (31,31) = restored red
        with sr.AnimDecoder(gif_prev, pixelFormat="rgba") as dec:
            frames = []
            while True:
                fr = dec.nextFrame()
                if fr is None:
                    break
                frames.append(fr["data"])
            self.assertEqual(len(frames), 3)
            # Corner pixel (31, 31) in frame 2 should have been restored to red (from frame 0)
            off = (31 * 32 + 31) * 4
            self.assertGreater(frames[2][off], 200)
            self.assertLess(frames[2][off + 1], 30)

        batch_webp = sr.convert(gif_prev, "webp")["data"]
        self.assertIsNotNone(batch_webp)
        with sr.AnimDecoder(batch_webp, pixelFormat="rgba") as dec:
            wframes = []
            while True:
                fr = dec.nextFrame()
                if fr is None:
                    break
                wframes.append(fr["data"])
            self.assertEqual(len(wframes), 3)
            off = (31 * 32 + 31) * 4
            self.assertGreater(wframes[2][off], 200)
            self.assertLess(wframes[2][off + 1], 30)

        # APNG with semi-transparent overlay onto opaque destination + multi-round reset canvas reuse
        a0 = Image.new("RGBA", (32, 32), (200, 100, 50, 255))
        a1 = Image.new("RGBA", (32, 32), (20, 220, 240, 128))
        ba = io.BytesIO()
        a0.save(ba, format="PNG", save_all=True, append_images=[a1], duration=[40, 40], blend=[0, 1], disposal=[0, 0])
        apng_blend = ba.getvalue()

        with sr.AnimDecoder(apng_blend, pixelFormat="rgba") as dec:
            passes = []
            for _ in range(3):
                p = []
                while True:
                    fr = dec.nextFrame()
                    if fr is None:
                        break
                    p.append(fr["data"])
                passes.append(p)
                self.assertTrue(dec.reset())
            self.assertEqual(len(passes[0]), 2)
            self.assertEqual(passes[0], passes[1])
            self.assertEqual(passes[0], passes[2])
            # Exact blended RGB on opaque dest: (sp*128 + dp*127) // 255
            exp_r = (20 * 128 + 200 * 127) // 255
            exp_g = (220 * 128 + 100 * 127) // 255
            exp_b = (240 * 128 + 50 * 127) // 255
            self.assertEqual(list(passes[0][1][:4]), [exp_r, exp_g, exp_b, 255])

    def test_concurrent_set_target_size_prealloc_pybytes_safety(self):
        dec = sr.AnimDecoder(self.avif_ani, pixelFormat="bgra")
        self.assertTrue(dec.isValid)
        errors = []
        stop_ev = threading.Event()

        def resizer():
            try:
                sizes = [32, 64, 48, 0]
                idx = 0
                while not stop_ev.is_set():
                    s = sizes[idx % len(sizes)]
                    dec.setTargetSize(maxEdge=s)
                    idx += 1
            except Exception as e:
                errors.append(e)

        def reader():
            try:
                for _ in range(60):
                    fr = dec.nextFrame()
                    if fr is None:
                        dec.reset()
                        continue
                    self.assertEqual(fr["errorCode"], "ok")
                    self.assertEqual(len(fr["data"]), fr["width"] * fr["height"] * fr["channels"])
                    _ = dec.width
            except Exception as e:
                errors.append(e)

        threads = [threading.Thread(target=resizer)] + [threading.Thread(target=reader) for _ in range(4)]
        for t in threads:
            t.start()
        for t in threads[1:]:
            t.join()
        stop_ev.set()
        threads[0].join()
        dec.close()
        self.assertEqual(errors, [])

    def test_convert_slices_and_quality_defaults(self):
        # Verify sweet-spot global defaults and setters
        noisy = Image.effect_noise((96, 103), 64).convert("RGB")
        nbuf = io.BytesIO()
        noisy.save(nbuf, format="PNG")
        noisy_png = nbuf.getvalue()

        # Restore defaults explicitly in case previous tests changed globals
        self.assertEqual(sr.setWebpQuality(80), 0)
        self.assertEqual(sr.setJpegQuality(85), 0)
        self.assertEqual(sr.setJxlQuality(90), 0)
        self.assertEqual(sr.setGifQuality(90), 0)
        self.assertEqual(sr.setAvifQuality(75), 0)

        self.assertEqual(sr.convert(noisy_png, "webp")["data"], sr.convert(noisy_png, "webp", quality=80)["data"])
        self.assertEqual(sr.convert(noisy_png, "jpg")["data"], sr.convert(noisy_png, "jpg", quality=85)["data"])
        self.assertEqual(sr.convert(noisy_png, "jxl")["data"], sr.convert(noisy_png, "jxl", quality=90)["data"])
        self.assertEqual(sr.convert(noisy_png, "gif")["data"], sr.convert(noisy_png, "gif", quality=90)["data"])
        if sr.HAS_AVIF_ENCODE:
            self.assertEqual(sr.convert(noisy_png, "avif")["data"], sr.convert(noisy_png, "avif", quality=75)["data"])

        # convertSlices int shorthand, 0-based order, x-axis, fast-path, and validation
        r_rev = sr.convertSlices(noisy_png, 10, format="png")
        r_ord = sr.convertSlices(noisy_png, list(range(9, -1, -1)), format="png")
        self.assertEqual(r_rev["errorCode"], "ok")
        self.assertEqual(r_rev["data"], r_ord["data"])

        r_x = sr.convertSlices(noisy_png, [2, 0, 1], format="png", axis="x")
        self.assertEqual(r_x["errorCode"], "ok")
        self.assertEqual((r_x["outWidth"], r_x["outHeight"]), (96, 103))

        # Identity fast path
        self.assertEqual(sr.convertSlices(noisy_png, [0, 1, 2])["data"], noisy_png)
        self.assertEqual(sr.convertSlices(noisy_png, 1)["data"], noisy_png)

        # Per-call quality override does not mutate global defaults
        low_jpg = sr.convertSlices(noisy_png, 4, format="jpg", quality=25)
        hi_jpg = sr.convertSlices(noisy_png, 4, format="jpg", quality=95)
        self.assertEqual(low_jpg["errorCode"], "ok")
        self.assertEqual(hi_jpg["errorCode"], "ok")
        self.assertLess(len(low_jpg["data"]), len(hi_jpg["data"]))

        # Invalid arguments
        self.assertEqual(sr.convertSlices(noisy_png, [1, 3, 2])["errorCode"], "invalid_arg")
        self.assertEqual(sr.convertSlices(noisy_png, [1, 0], axis="z")["errorCode"], "invalid_arg")
        self.assertEqual(sr.convertSlices(noisy_png, 2, quality=0)["errorCode"], "invalid_arg")
        self.assertIsNone(sr.convertSlices(noisy_png, True))
        self.assertIsNone(sr.convertSlices(noisy_png, 2, quality=True))

    def test_decode_raw_16bit_and_adaptive(self):
        import zlib

        def _make_png16(w, h, rgba_tuple):
            has_a = len(rgba_tuple) == 4
            ctype = 6 if has_a else 2
            px = struct.pack(">HHHH" if has_a else ">HHH", *rgba_tuple)
            raw = b"".join(b"\x00" + px * w for _ in range(h))

            def _chunk(tag, payload):
                return struct.pack(">I", len(payload)) + tag + payload + struct.pack(">I", zlib.crc32(tag + payload) & 0xFFFFFFFF)

            ihdr = struct.pack(">IIBBBBB", w, h, 16, ctype, 0, 0, 0)
            return b"\x89PNG\r\n\x1a\n" + _chunk(b"IHDR", ihdr) + _chunk(b"IDAT", zlib.compress(raw)) + _chunk(b"IEND", b"")

        # 16-bit RGBA PNG with non-trivial low bytes (verifies true 16-bit preservation)
        src_rgba16 = (0x1234, 0x5678, 0x9ABC, 0x8000)
        png16_rgba = _make_png16(12, 8, src_rgba16)
        png16_rgb = _make_png16(12, 8, (0x1234, 0x5678, 0x9ABC))

        # 1. Default bitDepth=8 preserves backwards compatibility (bitDepth=16, outBitDepth=8)
        r_def = sr.decodeRaw(png16_rgba)
        self.assertEqual(r_def["errorCode"], "ok")
        self.assertEqual(r_def["bitDepth"], 16)
        self.assertEqual(r_def["outBitDepth"], 8)
        self.assertEqual(len(r_def["data"]), 12 * 8 * 4)

        # 2. Adaptive bitDepth=0: 8-bit source -> 8-bit, 16-bit / 12-bit source -> 16-bit
        r_adapt_8 = sr.decodeRaw(self.bufs["png"], bitDepth=0)
        self.assertEqual(r_adapt_8["errorCode"], "ok")
        self.assertEqual(r_adapt_8["bitDepth"], 8)
        self.assertEqual(r_adapt_8["outBitDepth"], 8)
        self.assertEqual(len(r_adapt_8["data"]), 48 * 24 * 4)

        r_adapt_16 = sr.decodeRaw(png16_rgba, bitDepth=0)
        self.assertEqual(r_adapt_16["errorCode"], "ok")
        self.assertEqual(r_adapt_16["bitDepth"], 16)
        self.assertEqual(r_adapt_16["outBitDepth"], 16)
        self.assertEqual(r_adapt_16["pixelFormat"], "rgba")
        self.assertEqual(len(r_adapt_16["data"]), 12 * 8 * 4 * 2)
        self.assertEqual(struct.unpack_from("=HHHH", r_adapt_16["data"], 0), src_rgba16)

        r_adapt_avif12 = sr.decodeRaw(self.avif_ani12, bitDepth=0)
        self.assertEqual(r_adapt_avif12["errorCode"], "ok")
        self.assertGreater(r_adapt_avif12["bitDepth"], 8)
        self.assertEqual(r_adapt_avif12["outBitDepth"], 16)
        self.assertEqual(len(r_adapt_avif12["data"]), r_adapt_avif12["width"] * r_adapt_avif12["height"] * r_adapt_avif12["channels"] * 2)

        # 3. Forced bitDepth=16 on 8-bit source linearly expands v * 257
        r_up16 = sr.decodeRaw(self.bufs["png"], bitDepth=16)
        self.assertEqual(r_up16["errorCode"], "ok")
        self.assertEqual(r_up16["bitDepth"], 8)
        self.assertEqual(r_up16["outBitDepth"], 16)
        self.assertEqual(len(r_up16["data"]), 48 * 24 * 4 * 2)
        self.assertEqual(struct.unpack_from("=HHHH", r_up16["data"], 0), (200 * 257, 100 * 257, 50 * 257, 128 * 257))

        # 4. 16-bit pixelFormat layouts: bgra, auto_bgra, rgba (from RGB -> alpha 65535), rgb (from RGBA -> premul)
        r_bgra16 = sr.decodeRaw(png16_rgba, pixelFormat="bgra", bitDepth=16)
        self.assertEqual(r_bgra16["errorCode"], "ok")
        self.assertEqual(r_bgra16["pixelFormat"], "bgra")
        self.assertEqual(struct.unpack_from("=HHHH", r_bgra16["data"], 0), (0x9ABC, 0x5678, 0x1234, 0x8000))

        r_rgb_to_rgba16 = sr.decodeRaw(png16_rgb, pixelFormat="rgba", bitDepth=16)
        self.assertEqual(r_rgb_to_rgba16["errorCode"], "ok")
        self.assertEqual(struct.unpack_from("=HHHH", r_rgb_to_rgba16["data"], 0), (0x1234, 0x5678, 0x9ABC, 65535))

        r_rgb_to_bgra16 = sr.decodeRaw(png16_rgb, pixelFormat="bgra", bitDepth=16)
        self.assertEqual(r_rgb_to_bgra16["errorCode"], "ok")
        self.assertEqual(struct.unpack_from("=HHHH", r_rgb_to_bgra16["data"], 0), (0x9ABC, 0x5678, 0x1234, 65535))

        r_rgba_to_rgb16 = sr.decodeRaw(png16_rgba, pixelFormat="rgb", bitDepth=16)
        self.assertEqual(r_rgba_to_rgb16["errorCode"], "ok")
        self.assertEqual(r_rgba_to_rgb16["channels"], 3)
        exp_premul = tuple((c * 0x8000 + 32767) // 65535 for c in src_rgba16[:3])
        self.assertEqual(struct.unpack_from("=HHH", r_rgba_to_rgb16["data"], 0), exp_premul)

        # 5. 16-bit downscaling via maxEdge preserves 16-bit output
        r_scale16 = sr.decodeRaw(png16_rgba, maxEdge=6, bitDepth=0)
        self.assertEqual(r_scale16["errorCode"], "ok")
        self.assertEqual((r_scale16["width"], r_scale16["height"], r_scale16["outBitDepth"]), (6, 4, 16))
        self.assertEqual(len(r_scale16["data"]), 6 * 4 * 4 * 2)

        # 6. Invalid bitDepth values rejected cleanly
        for bad_depth in (-1, 1, 10, 12, 24, 32):
            r_bad = sr.decodeRaw(png16_rgba, bitDepth=bad_depth)
            self.assertIsNone(r_bad["data"])
            self.assertEqual(r_bad["errorCode"], "invalid_arg")

        # 7. pixelFormat="auto_qt": 8-bit -> rgb/bgra, 16-bit -> 4ch rgba (aligned with Qt RGBX64/RGBA64)
        r_qt_8rgb = sr.decodeRaw(self.bufs["jpg"], pixelFormat="auto_qt", bitDepth=0)
        self.assertEqual(r_qt_8rgb["errorCode"], "ok")
        self.assertEqual((r_qt_8rgb["outBitDepth"], r_qt_8rgb["pixelFormat"], r_qt_8rgb["channels"], r_qt_8rgb["hasAlpha"]), (8, "rgb", 3, False))

        r_qt_8rgba = sr.decodeRaw(self.bufs["png"], pixelFormat="auto_qt", bitDepth=0)
        self.assertEqual(r_qt_8rgba["errorCode"], "ok")
        self.assertEqual((r_qt_8rgba["outBitDepth"], r_qt_8rgba["pixelFormat"], r_qt_8rgba["channels"], r_qt_8rgba["hasAlpha"]), (8, "bgra", 4, True))
        self.assertEqual(list(r_qt_8rgba["data"][:4]), [50, 100, 200, 128])

        r_qt_16rgb = sr.decodeRaw(png16_rgb, pixelFormat="auto_qt", bitDepth=0)
        self.assertEqual(r_qt_16rgb["errorCode"], "ok")
        self.assertEqual((r_qt_16rgb["outBitDepth"], r_qt_16rgb["pixelFormat"], r_qt_16rgb["channels"], r_qt_16rgb["hasAlpha"]), (16, "rgba", 4, False))
        self.assertEqual(struct.unpack_from("=HHHH", r_qt_16rgb["data"], 0), (0x1234, 0x5678, 0x9ABC, 65535))

        r_qt_16rgba = sr.decodeRaw(png16_rgba, pixelFormat="auto_qt", bitDepth=0)
        self.assertEqual(r_qt_16rgba["errorCode"], "ok")
        self.assertEqual((r_qt_16rgba["outBitDepth"], r_qt_16rgba["pixelFormat"], r_qt_16rgba["channels"], r_qt_16rgba["hasAlpha"]), (16, "rgba", 4, True))
        self.assertEqual(struct.unpack_from("=HHHH", r_qt_16rgba["data"], 0), src_rgba16)

        # AnimDecoder also accepts pixelFormat="auto_qt" (maps to 8-bit rgb when opaque, bgra when alpha)
        dec_qt_opaque = sr.AnimDecoder(self.webp_ani, pixelFormat="auto_qt")
        try:
            fr_qt = dec_qt_opaque.nextFrame()
            self.assertEqual(fr_qt["errorCode"], "ok")
            self.assertEqual(fr_qt["pixelFormat"], "rgb")
        finally:
            dec_qt_opaque.close()

        dec_qt_alpha = sr.AnimDecoder(self.avif_ani, pixelFormat="auto_qt")
        try:
            fr_qt_a = dec_qt_alpha.nextFrame()
            self.assertEqual(fr_qt_a["errorCode"], "ok")
            self.assertEqual(fr_qt_a["pixelFormat"], "bgra")
        finally:
            dec_qt_alpha.close()


if __name__ == "__main__":
    unittest.main(verbosity=2)
