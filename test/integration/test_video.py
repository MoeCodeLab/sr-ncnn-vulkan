"""Unit tests for sr_vulkan.video without requiring a host ffmpeg binary."""

import io
import json
from pathlib import Path
import subprocess
import sys
import tempfile
from types import SimpleNamespace
import unittest
from unittest.mock import patch

REPO_ROOT = Path(__file__).resolve().parents[2]
if str(REPO_ROOT) not in sys.path:
    sys.path.insert(0, str(REPO_ROOT))

from sr_vulkan import video


class _FakePipeProcess:
    def __init__(self, stdout_data=b"", stderr_data=b"", returncode=0, sink=None):
        self.stdout = io.BytesIO(stdout_data)
        self.stderr = io.BytesIO(stderr_data)
        self._sink = sink if sink is not None else bytearray()
        self.stdin = _SinkWriter(self._sink)
        self._returncode = returncode
        self._terminated = False

    def poll(self):
        return self._returncode if self._terminated else None

    def wait(self, timeout=None):
        self._terminated = True
        return self._returncode

    def terminate(self):
        self._terminated = True

    def kill(self):
        self._terminated = True


class _SinkWriter:
    def __init__(self, target):
        self._target = target
        self.closed = False

    def write(self, data):
        if self.closed:
            raise BrokenPipeError("closed")
        self._target.extend(data)
        return len(data)

    def close(self):
        self.closed = True


class VideoModuleTests(unittest.TestCase):
    def test_probe_video_10bit_hdr_and_rotation(self):
        payload = {
            "streams": [
                {
                    "codec_type": "video",
                    "width": 1920,
                    "height": 1080,
                    "avg_frame_rate": "24000/1001",
                    "nb_frames": "120",
                    "duration": "5.005",
                    "pix_fmt": "yuv420p10le",
                    "bits_per_raw_sample": "10",
                    "color_primaries": "bt2020",
                    "color_transfer": "smpte2084",
                    "color_space": "bt2020nc",
                    "color_range": "tv",
                    "side_data_list": [{"rotation": -90}],
                },
                {"codec_type": "audio"},
                {"codec_type": "subtitle"},
            ],
            "format": {"duration": "5.005"},
        }
        completed = subprocess.CompletedProcess(
            ["ffprobe"], 0, stdout=json.dumps(payload).encode("utf-8"), stderr=b""
        )
        with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                patch("sr_vulkan.video.subprocess.run", return_value=completed):
            info = video.probe_video("ffmpeg", "in.mkv")

        self.assertEqual(info["width"], 1080)
        self.assertEqual(info["height"], 1920)
        self.assertEqual(info["fpsStr"], "24000/1001")
        self.assertEqual(info["totalFrames"], 120)
        self.assertEqual(info["bitDepth"], 10)
        self.assertTrue(info["isHdr"])
        self.assertTrue(info["hasAudio"])
        self.assertTrue(info["hasSubtitles"])

    def test_probe_video_ffmpeg_fallback(self):
        stderr = (
            "Input #0, matroska,webm, from 'in.mkv':\n"
            "  Duration: 00:00:10.00, start: 0.000000, bitrate: 1000 kb/s\n"
            "  Stream #0:0: Video: h264, yuv420p(tv, bt709), 1280x720, 25 fps, 25 tbr\n"
            "  Stream #0:1: Audio: aac, 48000 Hz, stereo\n"
        ).encode("utf-8")
        completed = subprocess.CompletedProcess(["ffmpeg"], 1, stdout=b"", stderr=stderr)
        with patch("sr_vulkan.video._resolve_ffprobe", return_value=None), \
                patch("sr_vulkan.video.subprocess.run", return_value=completed):
            info = video.probe_video("ffmpeg", "in.mkv")

        self.assertEqual(info["width"], 1280)
        self.assertEqual(info["height"], 720)
        self.assertEqual(info["fps"], 25.0)
        self.assertEqual(info["totalFrames"], 250)
        self.assertEqual(info["bitDepth"], 8)
        self.assertTrue(info["hasAudio"])
        self.assertFalse(info["hasSubtitles"])

    def test_upscale_video_8bit_mp4_defaults(self):
        in_w, in_h = 4, 2
        out_w, out_h = 8, 4
        frames_in = b"\x11" * (in_w * in_h * 3 * 2)
        encoded_sink = bytearray()
        cmds = []

        def fake_popen(cmd, **kwargs):
            cmds.append(list(cmd))
            if len(cmds) == 1:
                return _FakePipeProcess(stdout_data=frames_in)
            return _FakePipeProcess(sink=encoded_sink)

        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x22" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.005,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=2, duration=2 / 30.0,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="", colorTrc="", colorSpace="",
            colorRange="", isHdr=False, hasAudio=True, hasSubtitles=True, rotation=0,
        )

        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "out.mp4"
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                res = video.upscale_video("ffmpeg", "in.mp4", out_path, sr_module=fake_sr)

        self.assertEqual(res["frames"], 2)
        self.assertEqual(res["procBitDepth"], 8)
        self.assertEqual(res["outPixFmt"], "yuv420p")
        self.assertEqual(res["vcodec"], "libx264")
        self.assertFalse(res["cancelled"])
        self.assertEqual(len(encoded_sink), out_w * out_h * 3 * 2)
        self.assertIn("rgb24", cmds[0])
        self.assertIn("mov_text", cmds[1])

    def test_upscale_video_auto_10bit_pipe_and_metadata(self):
        in_w, in_h = 4, 2
        out_w, out_h = 8, 4
        frame_in_bytes = in_w * in_h * 3 * 2  # rgb48le
        frame_out_bytes = out_w * out_h * 3 * 2
        frames_in = b"\x01\x02" * (in_w * in_h * 3) + b"\x03\x04" * (in_w * in_h * 3)
        encoded_sink = bytearray()
        cmds = []

        def fake_popen(cmd, **kwargs):
            cmds.append(list(cmd))
            if len(cmds) == 1:
                return _FakePipeProcess(stdout_data=frames_in)
            return _FakePipeProcess(sink=encoded_sink)

        raw_calls = []

        def fake_process_raw(data, w, h, c, model, **kwargs):
            raw_calls.append((len(data), w, h, c, model, kwargs))
            return {
                "data": b"\xaa\xbb" * (out_w * out_h * 3),
                "procTick": 0.008,
                "error": "",
            }

        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=fake_process_raw,
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=24.0, fpsStr="24/1",
            totalFrames=2, duration=2 / 24.0,
            pixFmt="yuv420p10le", bitDepth=10, colorPrimaries="bt2020", colorTrc="smpte2084",
            colorSpace="bt2020nc", colorRange="tv", isHdr=True,
            hasAudio=True, hasSubtitles=True, rotation=0,
        )
        progress = []

        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "out.mkv"
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                res = video.upscale_video(
                    "ffmpeg", "in.mkv", out_path,
                    progress_callback=lambda done, total, fps: progress.append((done, total)),
                    sr_module=fake_sr,
                )

        self.assertEqual(res["frames"], 2)
        self.assertEqual(res["procBitDepth"], 16)
        self.assertEqual(res["outPixFmt"], "yuv420p10le")
        self.assertEqual(res["vcodec"], "libx265")
        self.assertEqual(len(encoded_sink), frame_out_bytes * 2)
        self.assertEqual(progress, [(1, 2), (2, 2)])
        self.assertEqual(len(raw_calls), 2)
        self.assertEqual(raw_calls[0][0], frame_in_bytes)
        self.assertEqual(raw_calls[0][5]["bitDepth"], 16)
        self.assertIn("rgb48le", cmds[0])
        self.assertIn("rgb48le", cmds[1])
        self.assertIn("yuv420p10le", cmds[1])
        self.assertIn("bt2020", cmds[1])
        self.assertIn("smpte2084", cmds[1])
        self.assertIn("-c:a", cmds[1])
        self.assertIn("-c:s", cmds[1])

    def test_upscale_video_cancel_via_callback(self):
        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3 * 3)
        cmds = []

        def fake_popen(cmd, **kwargs):
            cmds.append(list(cmd))
            if len(cmds) == 1:
                return _FakePipeProcess(stdout_data=frames_in)
            return _FakePipeProcess()

        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x22" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.005,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=3, duration=0.1,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="", colorTrc="", colorSpace="",
            colorRange="", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )

        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "out.mp4"
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                res = video.upscale_video(
                    "ffmpeg", "in.mp4", out_path,
                    progress_callback=lambda done, total, fps: done < 1,
                    sr_module=fake_sr,
                )

        self.assertTrue(res["cancelled"])
        self.assertEqual(res["frames"], 1)

    def test_probe_video_skips_attached_pic_cover_stream(self):
        payload = {
            "streams": [
                {
                    "index": 0,
                    "codec_type": "video",
                    "width": 1000,
                    "height": 1000,
                    "disposition": {"attached_pic": 1},
                },
                {
                    "index": 1,
                    "codec_type": "video",
                    "width": 1280,
                    "height": 720,
                    "avg_frame_rate": "30/1",
                    "nb_frames": "60",
                    "pix_fmt": "yuv420p",
                    "disposition": {"attached_pic": 0},
                },
            ],
            "format": {"duration": "2.0"},
        }
        completed = subprocess.CompletedProcess(
            ["ffprobe"], 0, stdout=json.dumps(payload).encode("utf-8"), stderr=b""
        )
        with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                patch("sr_vulkan.video.subprocess.run", return_value=completed):
            info = video.probe_video("ffmpeg", "in.mkv")

        self.assertEqual(info["width"], 1280)
        self.assertEqual(info["height"], 720)
        self.assertEqual(info.get("videoStreamIndex"), 1)

    def test_upscale_video_hw_encoder_omits_default_crf_and_rejects_truncated_frame(self):
        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3)
        cmds = []

        def fake_popen(cmd, **kwargs):
            cmds.append(list(cmd))
            if len(cmds) == 1:
                return _FakePipeProcess(stdout_data=frames_in)
            return _FakePipeProcess()

        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x22" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.005,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=1, duration=1 / 30.0,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="", colorTrc="", colorSpace="",
            colorRange="", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )
        fake_info["videoStreamIndex"] = 1  # type: ignore[typeddict-unknown-key]

        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "out.mp4"
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                video.upscale_video("ffmpeg", "in.mp4", out_path, vcodec="hevc_nvenc", sr_module=fake_sr)

            self.assertIn("-map", cmds[0])
            self.assertIn("0:1", cmds[0])
            self.assertNotIn("-crf", cmds[1])

            with patch("sr_vulkan.video.probe_video", return_value=fake_info):
                with self.assertRaises(ValueError):
                    video.upscale_video("ffmpeg", "in.mp4", out_path, width=16, sr_module=fake_sr)

            truncated = frames_in + b"\x00\x01"
            cmds.clear()

            def fake_popen_trunc(cmd, **kwargs):
                cmds.append(list(cmd))
                if len(cmds) == 1:
                    return _FakePipeProcess(stdout_data=truncated)
                return _FakePipeProcess()

            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen_trunc):
                with self.assertRaises(RuntimeError):
                    video.upscale_video("ffmpeg", "in.mp4", out_path, sr_module=fake_sr)

    def test_upscale_video_atomic_temp_file_preserves_existing_on_cancel_or_error(self):
        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3 * 2)
        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x22" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.005,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=2, duration=2 / 30.0,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="", colorTrc="", colorSpace="",
            colorRange="", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )

        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            out_path = root / "out.mp4"
            out_path.write_bytes(b"ORIGINAL_VIDEO")

            # 1. Cancel leaves original intact and cleans up temp file
            cmds = []

            def fake_popen_cancel(cmd, **kwargs):
                cmds.append(list(cmd))
                if len(cmds) == 1:
                    return _FakePipeProcess(stdout_data=frames_in)
                Path(cmd[-1]).write_bytes(b"PARTIAL_TEMP")
                return _FakePipeProcess()

            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen_cancel):
                res = video.upscale_video(
                    "ffmpeg", "in.mp4", out_path,
                    progress_callback=lambda done, total, fps: False,
                    sr_module=fake_sr,
                )
            self.assertTrue(res["cancelled"])
            self.assertNotEqual(cmds[1][-1], str(out_path))
            self.assertTrue(cmds[1][-1].endswith(".mp4"))
            self.assertEqual(out_path.read_bytes(), b"ORIGINAL_VIDEO")
            self.assertFalse(Path(cmds[1][-1]).exists())

            # 2. Encoder error leaves original intact and cleans up temp file
            cmds.clear()

            def fake_popen_fail(cmd, **kwargs):
                cmds.append(list(cmd))
                if len(cmds) == 1:
                    return _FakePipeProcess(stdout_data=frames_in)
                Path(cmd[-1]).write_bytes(b"CORRUPT_TEMP")
                return _FakePipeProcess(returncode=1, stderr_data=b"mux error")

            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen_fail):
                with self.assertRaises(RuntimeError):
                    video.upscale_video("ffmpeg", "in.mp4", out_path, sr_module=fake_sr)
            self.assertEqual(out_path.read_bytes(), b"ORIGINAL_VIDEO")
            self.assertFalse(Path(cmds[1][-1]).exists())

            # 3. Success atomically replaces target and removes temp file
            cmds.clear()

            def fake_popen_ok(cmd, **kwargs):
                cmds.append(list(cmd))
                if len(cmds) == 1:
                    return _FakePipeProcess(stdout_data=frames_in)
                Path(cmd[-1]).write_bytes(b"NEW_VIDEO")
                return _FakePipeProcess()

            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen_ok):
                res = video.upscale_video("ffmpeg", "in.mp4", out_path, sr_module=fake_sr)
            self.assertFalse(res["cancelled"])
            self.assertEqual(out_path.read_bytes(), b"NEW_VIDEO")
            self.assertFalse(Path(cmds[1][-1]).exists())


if __name__ == "__main__":
    unittest.main()
