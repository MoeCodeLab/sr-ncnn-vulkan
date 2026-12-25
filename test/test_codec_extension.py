"""Regression and stress tests for sr-vulkan 3.2.0 codec extensions:
probe(), enhanced decodeRaw(), AVIF decoding, AnimDecoder, bomb guard, and no-Vulkan PE imports.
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
        self.assertEqual(sr.getVersion(), "3.2.0")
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

    def test_convert_error_codes(self):
        self.assertEqual(sr.convert(self.bufs["png"], "gif")["errorCode"], "unsupported")
        self.assertEqual(sr.convert(self.bufs["png"], "avif")["errorCode"], "unsupported")
        self.assertEqual(sr.convert(self.bufs["png"], "xyz")["errorCode"], "invalid_arg")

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


if __name__ == "__main__":
    unittest.main(verbosity=2)
