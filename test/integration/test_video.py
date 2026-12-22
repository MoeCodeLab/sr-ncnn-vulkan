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
                "format": "raw",
                "inFormat": "raw",
                "inWidth": w,
                "inHeight": h,
                "outWidth": kwargs["outWidth"],
                "outHeight": kwargs["outHeight"],
                "channels": 3,
                "bitDepth": kwargs["bitDepth"],
                "modelIndex": model,
                "isAnimated": False,
                "backId": 0,
                "tick": 0.01,
                "decodeTick": 0.0,
                "procTick": 0.008,
                "encodeTick": 0.002,
                "error": "",
            }

        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=fake_process_raw,
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=24.0, fpsStr="24/1", totalFrames=2, duration=2 / 24.0,
            pixFmt="yuv420p10le", bitDepth=10, colorPrimaries="bt2020", colorTrc="smpte2084",
            colorSpace="bt2020nc", colorRange="tv", isHdr=True, hasAudio=True, hasSubtitles=True, rotation=0,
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
        # Check ffmpeg command lines
        self.assertIn("rgb48le", cmds[0])
        self.assertIn("rgb48le", cmds[1])
        self.assertIn("yuv420p10le", cmds[1])
        self.assertIn("bt2020", cmds[1])
        self.assertIn("smpte2084", cmds[1])
        self.assertIn("-c:a", cmds[1])
        self.assertIn("-c:s", cmds[1])

    def test_upscale_video_cancel_via_callback(self):
        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3 * 3)  # 3 8-bit frames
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
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )
        with tempfile.TemporaryDirectory() as tmp:
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                res = video.upscale_video(
                    "ffmpeg", "in.mp4", Path(tmp) / "out.mp4",
                    progress_callback=lambda done, total, fps: False,
                    sr_module=fake_sr,
                )

        self.assertTrue(res["cancelled"])
        self.assertEqual(res["frames"], 1)
        self.assertEqual(res["procBitDepth"], 8)
        self.assertEqual(res["vcodec"], "libx264")

    def test_upscale_video_controller_pause_resume_and_status_stages(self):
        import threading
        import time

        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3 * 3)  # 3 frames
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
                "procTick": 0.004,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=3, duration=0.1,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )

        ctrl = video.VideoTaskController()
        events = []
        paused_hit = threading.Event()

        def on_status(ev):
            events.append(dict(ev))
            if ev["stage"] == "running" and ev["frames"] == 1 and not paused_hit.is_set():
                ctrl.pause()
            elif ev["stage"] == "paused":
                paused_hit.set()

        result_holder = {}

        def run_worker():
            with tempfile.TemporaryDirectory() as tmp:
                with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                        patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                    result_holder["res"] = video.upscale_video(
                        "ffmpeg", "in.mp4", Path(tmp) / "out.mp4",
                        controller=ctrl,
                        status_callback=on_status,
                        sr_module=fake_sr,
                    )

        t = threading.Thread(target=run_worker)
        t.start()
        self.assertTrue(paused_hit.wait(timeout=3.0), "worker did not enter paused stage")
        self.assertTrue(ctrl.is_paused)
        time.sleep(0.08)
        self.assertEqual(events[-1]["frames"], 1)
        self.assertFalse(ctrl.toggle_pause())
        t.join(timeout=3.0)
        self.assertFalse(t.is_alive())

        res = result_holder["res"]
        self.assertFalse(res["cancelled"])
        self.assertEqual(res["frames"], 3)
        self.assertGreaterEqual(res["pausedTime"], 0.05)
        stages = [e["stage"] for e in events]
        self.assertEqual(stages[0], "probing")
        self.assertIn("paused", stages)
        self.assertIn("finalizing", stages)
        self.assertEqual(stages[-1], "done")
        self.assertEqual(events[-1]["percent"], 100.0)
        self.assertEqual(events[-1]["eta"], 0.0)
        self.assertGreaterEqual(events[-1]["pausedTime"], 0.05)

    def test_upscale_video_cancel_while_paused_and_cleanup(self):
        import threading

        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3 * 3)
        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x22" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.002,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=3, duration=0.1,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )

        with tempfile.TemporaryDirectory() as tmp:
            out_path = Path(tmp) / "partial.mp4"
            cmds = []

            def fake_popen(cmd, **kwargs):
                cmds.append(list(cmd))
                if len(cmds) == 1:
                    return _FakePipeProcess(stdout_data=frames_in)
                out_path.write_bytes(b"incomplete-mp4")
                return _FakePipeProcess()

            ctrl = video.VideoTaskController()
            paused_hit = threading.Event()
            stages = []

            def on_status(ev):
                stages.append(ev["stage"])
                if ev["stage"] == "running" and ev["frames"] == 1:
                    ctrl.pause()
                elif ev["stage"] == "paused":
                    paused_hit.set()

            holder = {}

            def run_worker():
                with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                        patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                    holder["res"] = video.upscale_video(
                        "ffmpeg", "in.mp4", out_path,
                        controller=ctrl,
                        status_callback=on_status,
                        cleanup_on_cancel=True,
                        sr_module=fake_sr,
                    )

            t = threading.Thread(target=run_worker)
            t.start()
            self.assertTrue(paused_hit.wait(timeout=3.0))
            ctrl.cancel()
            t.join(timeout=3.0)
            self.assertFalse(t.is_alive())

            self.assertTrue(holder["res"]["cancelled"])
            self.assertEqual(holder["res"]["frames"], 1)
            self.assertEqual(stages[-1], "cancelled")
            self.assertFalse(out_path.exists(), "partial output should be removed on cancel")

            # Pre-cancelled controller should skip spawning FFmpeg completely
            popen_calls = []
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=lambda *a, **kw: popen_calls.append(a)):
                res2 = video.upscale_video(
                    "ffmpeg", "in.mp4", out_path,
                    controller=ctrl,
                    sr_module=fake_sr,
                )
            self.assertTrue(res2["cancelled"])
            self.assertEqual(res2["frames"], 0)
            self.assertEqual(len(popen_calls), 0)

    def test_upscale_video_callback_interval_throttling(self):
        in_w, in_h = 4, 2
        frames_in = b"\x11" * (in_w * in_h * 3 * 5)  # 5 frames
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
                "procTick": 0.001,
                "error": "",
            },
            getLastError=lambda: "",
        )
        fake_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", totalFrames=5, duration=5 / 30.0,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, hasAudio=False, hasSubtitles=False, rotation=0,
        )
        running_frames = []
        stages = []

        def on_status(ev):
            stages.append(ev["stage"])
            if ev["stage"] == "running":
                running_frames.append(ev["frames"])

        with tempfile.TemporaryDirectory() as tmp:
            with patch("sr_vulkan.video.probe_video", return_value=fake_info), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen):
                res = video.upscale_video(
                    "ffmpeg", "in.mp4", Path(tmp) / "out.mp4",
                    status_callback=on_status,
                    callback_interval=10.0,
                    sr_module=fake_sr,
                )

        self.assertEqual(res["frames"], 5)
        self.assertEqual(running_frames, [1, 5])
        self.assertEqual(stages, ["probing", "running", "running", "finalizing", "done"])


if __name__ == "__main__":
    unittest.main()
