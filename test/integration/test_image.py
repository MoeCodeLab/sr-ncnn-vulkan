"""Unit tests for sr_vulkan.upscale_image without initializing native Vulkan."""

from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace
import unittest

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from sr_vulkan.image import upscale_image


class ImageHelperTests(unittest.TestCase):
    def test_upscale_image_auto_init_and_extension_inference(self):
        calls = []

        def fake_process(data, model, **kwargs):
            calls.append(("process", len(data), model, kwargs))
            return {
                "data": b"OUT_PNG",
                "format": kwargs["format"] or "png",
                "inFormat": "jpg",
                "inWidth": 100,
                "inHeight": 80,
                "outWidth": 200,
                "outHeight": 160,
                "bitDepth": 8,
                "modelIndex": model,
                "isAnimated": False,
                "backId": 0,
                "tick": 0.02,
                "decodeTick": 0.002,
                "procTick": 0.015,
                "encodeTick": 0.003,
                "error": "",
            }

        fake_sr = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: (calls.append(("init",)) or 0),
            setModelPath=lambda p: (calls.append(("setModelPath", p)) or 0),
            getGpuInfo=lambda: ["Fake GPU"],
            getCpuCoreNum=lambda: 8,
            initSet=lambda gpu, cpu=0: (calls.append(("initSet", gpu, cpu)) or 0),
            getModelList=lambda: [{"index": 17, "ttaIndex": 18, "scale": 2}],
            process=fake_process,
            getLastError=lambda: "",
        )

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "in.jpg"
            dst = root / "nested" / "out.webp"
            src.write_bytes(b"RAW_JPG")

            res = upscale_image(src, dst, model_path=root / "models", sr_module=fake_sr)
            self.assertTrue(dst.is_file())
            self.assertEqual(dst.read_bytes(), b"OUT_PNG")
            self.assertEqual(res["format"], "webp")
            self.assertEqual(res["outWidth"], 200)
            self.assertEqual([c[0] for c in calls], ["init", "setModelPath", "initSet", "process"])
            self.assertEqual(calls[3][3]["format"], "webp")
            self.assertEqual(calls[3][3]["scale"], 2.0)

    def test_upscale_image_exact_dimensions_and_cpu_fallback(self):
        calls = []

        fake_sr = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: -1,
            setModelPath=lambda p: 0,
            getGpuInfo=lambda: [],
            getCpuCoreNum=lambda: 4,
            initSet=lambda gpu, cpu=0: (calls.append(("initSet", gpu, cpu)) or 0),
            getModelList=lambda: [],
            process=lambda data, model, **kw: (
                calls.append(("process", kw))
                or {
                    "data": b"OUT_JXL",
                    "format": "jxl",
                    "inFormat": "png",
                    "inWidth": 64,
                    "inHeight": 64,
                    "outWidth": kw["width"],
                    "outHeight": kw["height"],
                    "bitDepth": 16,
                    "modelIndex": model,
                    "isAnimated": False,
                    "tick": 0.05,
                    "decodeTick": 0.01,
                    "procTick": 0.03,
                    "encodeTick": 0.01,
                    "error": "",
                }
            ),
            getLastError=lambda: "",
        )

        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.png"
            dst = Path(tmp) / "out.jxl"
            src.write_bytes(b"PNG16")
            res = upscale_image(src, dst, width=320, height=240, sr_module=fake_sr)
            self.assertEqual(calls[0], ("initSet", -1, 4))
            self.assertEqual(calls[1][1]["width"], 320)
            self.assertEqual(calls[1][1]["height"], 240)
            self.assertEqual(calls[1][1]["format"], "jxl")
            self.assertEqual(res["bitDepth"], 16)

    def test_upscale_image_missing_input_raises(self):
        with self.assertRaises(FileNotFoundError):
            upscale_image("nonexistent_input_file_xyz.jpg", "out.png", auto_init=False, sr_module=SimpleNamespace())

    def test_upscale_image_skip_model_preserves_1x_scale_and_validates_partial_dims(self):
        calls = []
        fake_sr = SimpleNamespace(
            init=lambda: 0,
            setModelPath=lambda p: 0,
            getGpuInfo=lambda: ["Microsoft Basic Render Driver"],
            getCpuCoreNum=lambda: 6,
            initSet=lambda gpu, cpu=0: (calls.append(("initSet", gpu, cpu)) or 0),
            getModelList=lambda: [],
            process=lambda data, model, **kw: (
                calls.append(("process", model, kw))
                or {
                    "data": b"OUT_WEBP",
                    "format": "webp",
                    "inFormat": "png",
                    "inWidth": 32,
                    "inHeight": 24,
                    "outWidth": 32,
                    "outHeight": 24,
                    "bitDepth": 8,
                    "modelIndex": model,
                    "isAnimated": False,
                    "tick": 0.01,
                    "decodeTick": 0.005,
                    "procTick": 0.0,
                    "encodeTick": 0.005,
                    "error": "",
                }
            ),
            getLastError=lambda: "",
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.png"
            dst = Path(tmp) / "out.webp"
            src.write_bytes(b"PNG")

            with self.assertRaises(ValueError):
                upscale_image(src, dst, width=100, auto_init=False, sr_module=fake_sr)

            upscale_image(src, dst, model_index=-1, sr_module=fake_sr)
            self.assertEqual(calls[0], ("initSet", -1, 6))
            self.assertEqual(calls[1][1], -1)
            self.assertEqual(calls[1][2]["scale"], 1.0)

    def test_upscale_image_avif_extension_inference(self):
        calls = []
        fake_sr = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: 0,
            setModelPath=lambda p: 0,
            getGpuInfo=lambda: ["Fake GPU"],
            getCpuCoreNum=lambda: 8,
            initSet=lambda gpu, cpu=0: 0,
            getModelList=lambda: [{"index": 17, "ttaIndex": 18, "scale": 2}],
            process=lambda data, model, **kw: (
                calls.append(kw)
                or {
                    "data": b"OUT_AVIF",
                    "format": kw["format"],
                    "inFormat": "avif",
                    "inWidth": 64,
                    "inHeight": 64,
                    "outWidth": 128,
                    "outHeight": 128,
                    "bitDepth": 8,
                    "modelIndex": model,
                    "isAnimated": False,
                    "tick": 0.02,
                    "decodeTick": 0.002,
                    "procTick": 0.015,
                    "encodeTick": 0.003,
                    "error": "",
                    "errorCode": "ok",
                }
            ),
            getLastError=lambda: "",
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.avif"
            dst = Path(tmp) / "out.avif"
            src.write_bytes(b"RAW_AVIF")
            res = upscale_image(src, dst, auto_init=False, sr_module=fake_sr)
            self.assertEqual(dst.read_bytes(), b"OUT_AVIF")
            self.assertEqual(calls[0]["format"], "avif")
            self.assertEqual(res["format"], "avif")

    def test_upscale_image_gif_extension_inference(self):
        calls = []
        fake_sr = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: 0,
            setModelPath=lambda p: 0,
            getGpuInfo=lambda: ["Fake GPU"],
            getCpuCoreNum=lambda: 8,
            initSet=lambda gpu, cpu=0: 0,
            getModelList=lambda: [{"index": 17, "ttaIndex": 18, "scale": 2}],
            process=lambda data, model, **kw: (
                calls.append(kw)
                or {
                    "data": b"GIF89a...",
                    "format": kw["format"],
                    "inFormat": "gif",
                    "inWidth": 64,
                    "inHeight": 64,
                    "outWidth": 128,
                    "outHeight": 128,
                    "bitDepth": 8,
                    "modelIndex": model,
                    "isAnimated": True,
                    "tick": 0.02,
                    "decodeTick": 0.002,
                    "procTick": 0.015,
                    "encodeTick": 0.003,
                    "error": "",
                    "errorCode": "ok",
                }
            ),
            getLastError=lambda: "",
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.gif"
            dst = Path(tmp) / "out.gif"
            src.write_bytes(b"RAW_GIF")
            res = upscale_image(src, dst, auto_init=False, sr_module=fake_sr)
            self.assertEqual(dst.read_bytes(), b"GIF89a...")
            self.assertEqual(calls[0]["format"], "gif")
            self.assertEqual(res["format"], "gif")

    def test_upscale_image_quality_forwarding_and_validation(self):
        calls = []
        fake_sr = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: 0,
            setModelPath=lambda p: 0,
            getGpuInfo=lambda: ["Fake GPU"],
            getCpuCoreNum=lambda: 8,
            initSet=lambda gpu, cpu=0: 0,
            getModelList=lambda: [{"index": 17, "ttaIndex": 18, "scale": 2}],
            process=lambda data, model, **kw: (
                calls.append(kw)
                or {
                    "data": b"OUT_JPG",
                    "format": kw["format"],
                    "inFormat": "jpg",
                    "inWidth": 64,
                    "inHeight": 64,
                    "outWidth": 128,
                    "outHeight": 128,
                    "bitDepth": 8,
                    "modelIndex": model,
                    "isAnimated": False,
                    "tick": 0.01,
                    "decodeTick": 0.001,
                    "procTick": 0.008,
                    "encodeTick": 0.001,
                    "error": "",
                    "errorCode": "ok",
                }
            ),
            getLastError=lambda: "",
        )
        with tempfile.TemporaryDirectory() as tmp:
            src = Path(tmp) / "in.jpg"
            dst = Path(tmp) / "out.jpg"
            src.write_bytes(b"RAW_JPG")

            # Explicit quality is forwarded
            upscale_image(src, dst, quality=85, auto_init=False, sr_module=fake_sr)
            self.assertEqual(calls[-1].get("quality"), 85)

            # Default quality=None omits kwarg for mock/legacy compatibility
            upscale_image(src, dst, auto_init=False, sr_module=fake_sr)
            self.assertNotIn("quality", calls[-1])

            # Invalid quality raises ValueError
            for bad in (0, -1, 101, True, "85"):
                with self.assertRaises(ValueError):
                    upscale_image(src, dst, quality=bad, auto_init=False, sr_module=fake_sr)

    def test_upscale_image_extension_validation_and_precedence(self):
        calls = []

        def fake_process(data, model, **kw):
            calls.append(kw)
            return {
                "data": b"OUT_BYTES",
                "format": kw["format"] or "jpg",
                "inFormat": "jpg",
                "inWidth": 32,
                "inHeight": 32,
                "outWidth": 64,
                "outHeight": 64,
                "bitDepth": 8,
                "modelIndex": model,
                "requestedModelIndex": model,
                "isAnimated": False,
                "tick": 0.01,
                "decodeTick": 0.001,
                "procTick": 0.008,
                "encodeTick": 0.001,
                "error": "",
                "errorCode": "ok",
            }

        fake_sr = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            getModelList=lambda: [{"index": 17, "ttaIndex": 18, "scale": 2}],
            process=fake_process,
            getLastError=lambda: "",
        )

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "in.jpg"
            src.write_bytes(b"RAW_JPG")

            # Read-only and unknown extensions must fail before processing and keep existing file
            for bad_name in ("out.heic", "out.HEIF", "out.psd", "out.pnm", "out.cur", "out.xyz"):
                dst = root / bad_name
                dst.write_bytes(b"KEEP_ME")
                with self.assertRaises(ValueError):
                    upscale_image(src, dst, model_index=-1, auto_init=False, sr_module=fake_sr)
                self.assertEqual(dst.read_bytes(), b"KEEP_ME")
            self.assertEqual(len(calls), 0)

            # No extension keeps input format ("")
            no_ext = root / "out_no_ext"
            upscale_image(src, no_ext, model_index=-1, auto_init=False, sr_module=fake_sr)
            self.assertEqual(calls[-1]["format"], "")
            self.assertEqual(no_ext.read_bytes(), b"OUT_BYTES")

            # Case-insensitive and alias extensions
            for name, expected_fmt in (("out.PNG", "png"), ("out.JPEG", "jpeg"), ("out.TIF", "tiff")):
                dst = root / name
                upscale_image(src, dst, model_index=-1, auto_init=False, sr_module=fake_sr)
                self.assertEqual(calls[-1]["format"], expected_fmt)

            # Explicit format overrides extension
            override_dst = root / "out.xyz"
            upscale_image(src, override_dst, model_index=-1, format="png", auto_init=False, sr_module=fake_sr)
            self.assertEqual(calls[-1]["format"], "png")
            self.assertEqual(override_dst.read_bytes(), b"OUT_BYTES")

    def test_upscale_image_checks_set_model_path_and_preserves_target_on_failure(self):
        fake_sr_bad_path = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            init=lambda: 0,
            setModelPath=lambda p: -1,
            getGpuInfo=lambda: ["Fake GPU"],
            getCpuCoreNum=lambda: 4,
            initSet=lambda gpu, cpu=0: 0,
            getModelList=lambda: [],
            process=lambda *a, **kw: {},
            getLastError=lambda: "bad model path",
        )
        fake_sr_fail_proc = SimpleNamespace(
            MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X=17,
            getModelList=lambda: [],
            process=lambda *a, **kw: {"data": None, "error": "encode failed", "errorCode": "io_error"},
            getLastError=lambda: "encode failed",
        )
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            src = root / "in.jpg"
            dst = root / "out.png"
            src.write_bytes(b"RAW_JPG")
            dst.write_bytes(b"OLD_CONTENT")

            with self.assertRaisesRegex(RuntimeError, "setModelPath failed"):
                upscale_image(src, dst, model_path=root / "m", auto_init=True, sr_module=fake_sr_bad_path)
            with self.assertRaisesRegex(RuntimeError, "setModelPath failed"):
                upscale_image(src, dst, model_path=root / "m", auto_init=False, sr_module=fake_sr_bad_path)
            with self.assertRaisesRegex(RuntimeError, "encode failed"):
                upscale_image(src, dst, model_index=-1, auto_init=False, sr_module=fake_sr_fail_proc)
            self.assertEqual(dst.read_bytes(), b"OLD_CONTENT")
            self.assertEqual([p.name for p in root.iterdir() if ".tmp" in p.name], [])

    def test_package_import_error_and_heif_plugin_discovery(self):
        import warnings
        from unittest.mock import patch
        import sr_vulkan as pkg

        orig_err = ImportError("DLL load failed while importing sr_vulkan")
        with patch.object(pkg, "sr_vulkan", None), patch.object(pkg, "_IMPORT_ERROR", orig_err):
            with self.assertRaises(ImportError) as ctx:
                pkg._require_native_module()
            self.assertIs(ctx.exception.__cause__, orig_err)
            self.assertIn("DLL load failed", str(ctx.exception))

        fake_sr_ok = SimpleNamespace(registerHeifLibrary=lambda p: True, getLastError=lambda: "")
        fake_sr_fail = SimpleNamespace(registerHeifLibrary=lambda p: False, getLastError=lambda: "bad heif abi")

        # 1. Plugin not installed -> silent
        with patch.dict(sys.modules, {"sr_vulkan_plugin_heif": None}):
            with warnings.catch_warnings(record=True) as caught:
                warnings.simplefilter("always")
                st = pkg._discover_heif_plugin(fake_sr_ok)
            self.assertEqual(st["status"], "not_installed")
            self.assertEqual(caught, [])

        # 2. Plugin fails inside get_library_path -> warns, non-fatal
        bad_plugin = SimpleNamespace(get_library_path=lambda: (_ for _ in ()).throw(RuntimeError("corrupt")))
        with patch.dict(sys.modules, {"sr_vulkan_plugin_heif": bad_plugin}):
            with warnings.catch_warnings(record=True) as caught:
                warnings.simplefilter("always")
                st = pkg._discover_heif_plugin(fake_sr_ok)
            self.assertEqual(st["status"], "load_error")
            self.assertIn("corrupt", st["error"])
            self.assertTrue(len(caught) >= 1)

        # 3. registerHeifLibrary returns False -> warns, records getLastError
        good_plugin = SimpleNamespace(get_library_path=lambda: "/tmp/heif.dll")
        with patch.dict(sys.modules, {"sr_vulkan_plugin_heif": good_plugin}):
            with warnings.catch_warnings(record=True) as caught:
                warnings.simplefilter("always")
                st = pkg._discover_heif_plugin(fake_sr_fail)
            self.assertEqual(st["status"], "register_failed")
            self.assertIn("bad heif abi", st["error"])
            self.assertTrue(len(caught) >= 1)


if __name__ == "__main__":
    unittest.main()
