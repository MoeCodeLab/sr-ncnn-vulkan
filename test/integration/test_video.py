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
            width=in_w, height=in_h, fps=24.0, fpsStr="24/1", rFpsStr="24/1", startTimeStr="0/1",
            totalFrames=2, duration=2 / 24.0,
            pixFmt="yuv420p10le", bitDepth=10, colorPrimaries="bt2020", colorTrc="smpte2084",
            colorSpace="bt2020nc", colorRange="tv", isHdr=True, isVfr=False,
            hasAudio=True, hasSubtitles=True, subtitleStreams=[], rotation=0, usedFfprobe=True,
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
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", rFpsStr="30/1", startTimeStr="0/1",
            totalFrames=3, duration=0.1,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, isVfr=False,
            hasAudio=False, hasSubtitles=False, subtitleStreams=[], rotation=0, usedFfprobe=True,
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
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", rFpsStr="30/1", startTimeStr="0/1",
            totalFrames=3, duration=0.1,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, isVfr=False,
            hasAudio=False, hasSubtitles=False, subtitleStreams=[], rotation=0, usedFfprobe=True,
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
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", rFpsStr="30/1", startTimeStr="0/1",
            totalFrames=3, duration=0.1,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, isVfr=False,
            hasAudio=False, hasSubtitles=False, subtitleStreams=[], rotation=0, usedFfprobe=True,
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
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", rFpsStr="30/1", startTimeStr="0/1",
            totalFrames=5, duration=5 / 30.0,
            pixFmt="yuv420p", bitDepth=8, colorPrimaries="bt709", colorTrc="bt709",
            colorSpace="bt709", colorRange="tv", isHdr=False, isVfr=False,
            hasAudio=False, hasSubtitles=False, subtitleStreams=[], rotation=0, usedFfprobe=True,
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
        self.assertFalse(res["paused"])
        self.assertEqual(running_frames, [1, 5])
        self.assertEqual(stages, ["probing", "running", "running", "finalizing", "done"])

    def test_subprocess_kwargs_platform_isolation(self):
        with patch("sr_vulkan.video.os.name", "nt"):
            kw = video._subprocess_kwargs(long_running=True)
            self.assertIn("creationflags", kw)
            self.assertNotIn("start_new_session", kw)
        with patch("sr_vulkan.video.os.name", "posix"):
            self.assertEqual(video._subprocess_kwargs(long_running=True), {"start_new_session": True})
            self.assertEqual(video._subprocess_kwargs(long_running=False), {})

    def test_probe_ffmpeg_capabilities(self):
        with tempfile.TemporaryDirectory() as tmp:
            bin_dir = Path(tmp) / "bin"
            bin_dir.mkdir()
            exe_ext = ".exe" if video.os.name == "nt" else ""
            ff = bin_dir / f"ffmpeg{exe_ext}"
            fp = bin_dir / f"ffprobe{exe_ext}"
            ff.write_bytes(b"")
            fp.write_bytes(b"")

            def fake_run(cmd, **kwargs):
                if "-version" in cmd:
                    return subprocess.CompletedProcess(cmd, 0, stdout=b"ffmpeg version 7.1-full\n", stderr=b"")
                if "-encoders" in cmd:
                    return subprocess.CompletedProcess(
                        cmd, 0,
                        stdout=b" V..... h264_nvenc NVIDIA\n V..... hevc_nvenc NVIDIA\n",
                        stderr=b"",
                    )
                if "-filters" in cmd:
                    return subprocess.CompletedProcess(cmd, 0, stdout=b" ... zscale V->V\n", stderr=b"")
                return subprocess.CompletedProcess(cmd, 1, stdout=b"", stderr=b"unknown")

            with patch("sr_vulkan.video.subprocess.run", side_effect=fake_run):
                caps = video.probe_ffmpeg_capabilities(tmp)

        self.assertTrue(caps["available"])
        self.assertEqual(caps["ffmpegPath"], str(ff))
        self.assertEqual(caps["ffprobePath"], str(fp))
        self.assertEqual(caps["version"], "7.1-full")
        self.assertEqual(caps["hwEncoders"], ["h264_nvenc", "hevc_nvenc"])
        self.assertTrue(caps["hasZscale"])
        self.assertEqual(caps["error"], "")

    def test_probe_video_require_ffprobe_raises(self):
        with patch("sr_vulkan.video._resolve_ffprobe", return_value=None):
            with self.assertRaises(video.FfprobeNotFoundError):
                video.probe_video("ffmpeg", "in.mkv", require_ffprobe=True)

    def test_probe_video_bframe_and_mkv_1ms_cfr_not_vfr(self):
        # 23.976fps in MKV 1ms timebase with B-frame out-of-order PTS
        stream_payload = {
            "streams": [{
                "codec_type": "video",
                "width": 1920, "height": 1080,
                "avg_frame_rate": "24000/1001", "r_frame_rate": "24000/1001",
                "time_base": "1/1000", "start_time": "0.000", "duration": "10.0",
                "pix_fmt": "yuv420p",
            }],
            "format": {"duration": "10.0"},
        }
        # Out-of-order B-frame presentation timestamps quantized to 1ms
        ordered_pts = [round(i * 1001 / 24000.0, 3) for i in range(60)]
        bframe_order = []
        for i in range(0, len(ordered_pts), 3):
            chunk = ordered_pts[i:i + 3]
            if len(chunk) == 3:
                bframe_order.extend([chunk[0], chunk[2], chunk[1]])
            else:
                bframe_order.extend(chunk)
        pkt_payload = {"packets": [{"pts_time": f"{t:.3f}"} for t in bframe_order]}

        def fake_run(cmd, **kwargs):
            if "-show_streams" in cmd:
                return subprocess.CompletedProcess(cmd, 0, stdout=json.dumps(stream_payload).encode(), stderr=b"")
            return subprocess.CompletedProcess(cmd, 0, stdout=json.dumps(pkt_payload).encode(), stderr=b"")

        with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                patch("sr_vulkan.video.subprocess.run", side_effect=fake_run):
            info = video.probe_video("ffmpeg", "cfr_bframe.mkv", require_ffprobe=True)
        self.assertFalse(info["isVfr"])
        self.assertTrue(info["usedFfprobe"])

        # True VFR: mix of 30fps and 10fps intervals
        vfr_pts = [0.0, 0.033, 0.066, 0.166, 0.266, 0.299, 0.399, 0.499, 0.532, 0.632]
        vfr_pkt_payload = {"packets": [{"pts_time": f"{t:.3f}"} for t in vfr_pts]}

        def fake_run_vfr(cmd, **kwargs):
            if "-show_streams" in cmd:
                return subprocess.CompletedProcess(cmd, 0, stdout=json.dumps(stream_payload).encode(), stderr=b"")
            return subprocess.CompletedProcess(cmd, 0, stdout=json.dumps(vfr_pkt_payload).encode(), stderr=b"")

        with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                patch("sr_vulkan.video.subprocess.run", side_effect=fake_run_vfr):
            vfr_info = video.probe_video("ffmpeg", "vfr.mkv", require_ffprobe=True)
        self.assertTrue(vfr_info["isVfr"])

    def test_subtitle_policy_and_hw_encoder_flags(self):
        info = video.VideoInfo(
            width=16, height=16, fps=30.0, fpsStr="30/1", rFpsStr="30/1", startTimeStr="0/1",
            totalFrames=10, duration=1 / 3.0, pixFmt="yuv420p", bitDepth=8,
            colorPrimaries="bt709", colorTrc="bt709", colorSpace="bt709", colorRange="tv",
            isHdr=False, isVfr=False, hasAudio=True, hasSubtitles=True,
            subtitleStreams=[
                {"index": 2, "subIndex": 0, "codecName": "hdmv_pgs_subtitle", "language": "eng"},
                {"index": 3, "subIndex": 1, "codecName": "subrip", "language": "chi"},
            ],
            rotation=0, usedFfprobe=True,
        )
        with self.assertRaises(video.IncompatibleSubtitleError):
            video._resolve_subtitle_args("out.mp4", info, True, "strict")

        skipped = video._resolve_subtitle_args("out.mp4", info, True, "skip_incompatible")
        self.assertEqual(skipped, ["-map", "1:s:1", "-c:s", "mov_text"])

        # Hardware encoder defaults omit -crf / -preset; explicit values map per encoder
        hw_default_cmd = video._build_video_encoder_cmd(
            "ffmpeg", "seg.mkv", info, pipe_pix_fmt="rgb24", out_w=32, out_h=32,
            fps_str="30/1", out_vcodec="h264_nvenc", out_pix_fmt="yuv420p",
            crf=video._UNSET, preset=video._UNSET, hdr_mode="auto", closed_gop_frames=60,
        )
        self.assertNotIn("-crf", hw_default_cmd)
        self.assertNotIn("-preset", hw_default_cmd)
        self.assertIn("-strict_gop", hw_default_cmd)
        self.assertIn("-no-scenecut", hw_default_cmd)

        hw_explicit_cmd = video._build_video_encoder_cmd(
            "ffmpeg", "seg.mkv", info, pipe_pix_fmt="rgb24", out_w=32, out_h=32,
            fps_str="30/1", out_vcodec="hevc_nvenc", out_pix_fmt="p010le",
            crf=22, preset="p4", hdr_mode="auto", closed_gop_frames=90,
        )
        self.assertIn("-cq", hw_explicit_cmd)
        self.assertIn("22", hw_explicit_cmd)
        self.assertIn("-preset", hw_explicit_cmd)
        self.assertIn("p4", hw_explicit_cmd)

        x265_cmd = video._build_video_encoder_cmd(
            "ffmpeg", "seg.mkv", info, pipe_pix_fmt="rgb48le", out_w=32, out_h=32,
            fps_str="30/1", out_vcodec="libx265", out_pix_fmt="yuv420p10le",
            crf=20, preset="slow", hdr_mode="auto", closed_gop_frames=120,
        )
        self.assertIn("-x265-params", x265_cmd)
        self.assertIn("open-gop=0:scenecut=0", x265_cmd)

    def test_segmented_vfr_gate_resume_trim_zscale_and_graceful_pause(self):
        in_w, in_h = 4, 2
        frame_bytes = in_w * in_h * 3
        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x33" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.002,
                "error": "",
            },
            getLastError=lambda: "",
        )
        vfr_info = video.VideoInfo(
            width=in_w, height=in_h, fps=24.0, fpsStr="24/1", rFpsStr="24/1", startTimeStr="0/1",
            totalFrames=6, duration=0.25, pixFmt="yuv420p10le", bitDepth=10,
            colorPrimaries="bt2020", colorTrc="smpte2084", colorSpace="bt2020nc", colorRange="tv",
            isHdr=True, isVfr=True, hasAudio=True, hasSubtitles=False, subtitleStreams=[],
            rotation=0, usedFfprobe=True,
        )

        with tempfile.TemporaryDirectory() as tmp:
            tmp_p = Path(tmp)
            src_file = tmp_p / "input.mkv"
            src_file.write_bytes(b"fake-video-content-123456")
            work_dir = tmp_p / "work"
            out_file = tmp_p / "final.mkv"

            # 1. VFR confirmation gate
            with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                    patch("sr_vulkan.video.probe_video", return_value=vfr_info):
                with self.assertRaises(video.VfrConfirmationRequiredError):
                    video.upscale_video_segmented(
                        "ffmpeg", src_file, out_file, work_dir,
                        segment=video.SegmentConfig(allow_vfr_to_cfr=False),
                        sr_module=fake_sr,
                    )

            # 2. First run: graceful pause after frame 2 (segment cap = 4 frames)
            ctrl = video.VideoTaskController()
            committed_run1 = []
            run1_cmds = []

            def fake_popen_run1(cmd, **kwargs):
                run1_cmds.append(list(cmd))
                if "-i" in cmd and str(src_file) in cmd:
                    return _FakePipeProcess(stdout_data=b"\x11" * (frame_bytes * 6))
                # Segment encoder writes dummy file at last arg
                Path(cmd[-1]).write_bytes(b"seg-bytes")
                return _FakePipeProcess()

            def on_progress_run1(done, total, fps):
                if done == 2:
                    ctrl.request_graceful_stop()
                return True

            with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                    patch("sr_vulkan.video.probe_video", return_value=vfr_info), \
                    patch("sr_vulkan.video._check_zscale_filter"), \
                    patch("sr_vulkan.video._probe_segment_frame_count", return_value=2), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen_run1):
                res1 = video.upscale_video_segmented(
                    "ffmpeg", src_file, out_file, work_dir,
                    encode=video.VideoEncodeConfig(hdr_mode="sdr", vcodec="libx264", crf=20, preset="medium"),
                    segment=video.SegmentConfig(
                        segment_seconds=1.0, max_segment_frames=4,
                        allow_vfr_to_cfr=True, resume=True, model_identity="builtin:test",
                    ),
                    progress_callback=on_progress_run1,
                    on_segment_committed=committed_run1.append,
                    controller=ctrl,
                    callback_interval=0.0,
                    sr_module=fake_sr,
                )

            self.assertTrue(res1["paused"])
            self.assertFalse(res1["cancelled"])
            self.assertEqual(res1["frames"], 2)
            self.assertEqual(len(committed_run1), 1)
            self.assertEqual(committed_run1[0]["actualFrames"], 2)
            self.assertFalse(committed_run1[0]["isFinal"])
            self.assertTrue((work_dir / "manifest.json").is_file())
            self.assertTrue((work_dir / "seg_0000.mkv").is_file())

            # 3. ManifestMismatchError when params change
            with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                    patch("sr_vulkan.video.probe_video", return_value=vfr_info), \
                    patch("sr_vulkan.video._check_zscale_filter"):
                with self.assertRaises(video.ManifestMismatchError):
                    video.upscale_video_segmented(
                        "ffmpeg", src_file, out_file, work_dir,
                        encode=video.VideoEncodeConfig(hdr_mode="sdr", vcodec="libx264", crf=16, preset="medium"),
                        segment=video.SegmentConfig(
                            segment_seconds=1.0, max_segment_frames=4,
                            allow_vfr_to_cfr=True, resume=True, model_identity="builtin:test",
                        ),
                        sr_module=fake_sr,
                    )

            # 4. Resume run: remaining 4 frames -> completes and runs final concat with duration
            run2_cmds = []
            mux_cmds = []
            concat_text_holder = []

            def fake_popen_run2(cmd, **kwargs):
                run2_cmds.append(list(cmd))
                if "-i" in cmd and str(src_file) in cmd:
                    return _FakePipeProcess(stdout_data=b"\x22" * (frame_bytes * 4))
                Path(cmd[-1]).write_bytes(b"seg-bytes-2")
                return _FakePipeProcess()

            def fake_run_mux(cmd, **kwargs):
                mux_cmds.append(list(cmd))
                if "-f" in cmd and "concat" in cmd:
                    cfile = Path(cmd[cmd.index("-i") + 1])
                    concat_text_holder.append(cfile.read_text(encoding="utf-8"))
                    Path(cmd[-1]).write_bytes(b"final-muxed-mkv")
                return subprocess.CompletedProcess(cmd, 0, stdout=b"{}", stderr=b"")

            with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                    patch("sr_vulkan.video.probe_video", return_value=vfr_info), \
                    patch("sr_vulkan.video._check_zscale_filter"), \
                    patch("sr_vulkan.video._probe_audio_start_time", return_value=None), \
                    patch("sr_vulkan.video._probe_segment_frame_count", return_value=4), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen_run2), \
                    patch("sr_vulkan.video.subprocess.run", side_effect=fake_run_mux):
                res2 = video.upscale_video_segmented(
                    "ffmpeg", src_file, out_file, work_dir,
                    encode=video.VideoEncodeConfig(hdr_mode="sdr", vcodec="libx264", crf=20, preset="medium"),
                    segment=video.SegmentConfig(
                        segment_seconds=1.0, max_segment_frames=4,
                        allow_vfr_to_cfr=True, resume=True, model_identity="builtin:test",
                    ),
                    callback_interval=0.0,
                    sr_module=fake_sr,
                )

            self.assertFalse(res2["paused"])
            self.assertFalse(res2["cancelled"])
            self.assertEqual(res2["frames"], 6)
            self.assertTrue(out_file.is_file())
            self.assertFalse(work_dir.exists())

            # Verify decoder resume command: -copyts, local anchor, trim BEFORE zscale
            dec_cmd = run2_cmds[0]
            self.assertIn("-ss", dec_cmd)
            self.assertIn("-copyts", dec_cmd)
            vf_arg = dec_cmd[dec_cmd.index("-vf") + 1]
            self.assertIn("fps=24/1:start_time=0/1", vf_arg)
            self.assertIn("trim=start_frame=2", vf_arg)
            self.assertLess(vf_arg.index("trim=start_frame=2"), vf_arg.index("zscale="))

            # Verify concat.txt contains explicit durations and final mux has rotate=0
            self.assertEqual(len(concat_text_holder), 1)
            self.assertIn("file 'seg_0000.mkv'", concat_text_holder[0])
            self.assertIn("file 'seg_0001.mkv'", concat_text_holder[0])
            self.assertIn("duration ", concat_text_holder[0])
            self.assertTrue(any("rotate=0" in c for c in mux_cmds))

    def test_segmented_wall_clock_rotation(self):
        in_w, in_h = 4, 2
        frame_bytes = in_w * in_h * 3
        fake_sr = SimpleNamespace(
            MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X=41,
            getModelList=lambda: [{"index": 41, "ttaIndex": 42, "scale": 2}],
            processRaw=lambda data, w, h, c, m, **kw: {
                "data": b"\x44" * (kw["outWidth"] * kw["outHeight"] * 3),
                "procTick": 0.001,
                "error": "",
            },
            getLastError=lambda: "",
        )
        cfr_info = video.VideoInfo(
            width=in_w, height=in_h, fps=30.0, fpsStr="30/1", rFpsStr="30/1", startTimeStr="0/1",
            totalFrames=3, duration=0.1, pixFmt="yuv420p", bitDepth=8,
            colorPrimaries="bt709", colorTrc="bt709", colorSpace="bt709", colorRange="tv",
            isHdr=False, isVfr=False, hasAudio=False, hasSubtitles=False, subtitleStreams=[],
            rotation=0, usedFfprobe=True,
        )
        committed = []
        with tempfile.TemporaryDirectory() as tmp:
            tmp_p = Path(tmp)
            src_file = tmp_p / "in.mkv"
            src_file.write_bytes(b"wall-clock-test")
            work_dir = tmp_p / "work"
            out_file = tmp_p / "out.mkv"

            def fake_popen(cmd, **kwargs):
                if "-i" in cmd and str(src_file) in cmd:
                    return _FakePipeProcess(stdout_data=b"\x11" * (frame_bytes * 3))
                Path(cmd[-1]).write_bytes(b"seg")
                return _FakePipeProcess()

            def fake_run(cmd, **kwargs):
                if "-f" in cmd and "concat" in cmd:
                    Path(cmd[-1]).write_bytes(b"final")
                return subprocess.CompletedProcess(cmd, 0, stdout=b"{}", stderr=b"")

            with patch("sr_vulkan.video._resolve_ffprobe", return_value="ffprobe"), \
                    patch("sr_vulkan.video.probe_video", return_value=cfr_info), \
                    patch("sr_vulkan.video._probe_segment_frame_count", return_value=1), \
                    patch("sr_vulkan.video.subprocess.Popen", side_effect=fake_popen), \
                    patch("sr_vulkan.video.subprocess.run", side_effect=fake_run):
                res = video.upscale_video_segmented(
                    "ffmpeg", src_file, out_file, work_dir,
                    segment=video.SegmentConfig(
                        segment_seconds=60.0, max_segment_frames=600, max_segment_wall_s=0.0,
                        resume=False,
                    ),
                    on_segment_committed=committed.append,
                    sr_module=fake_sr,
                )

        self.assertEqual(res["frames"], 3)
        self.assertEqual(len(committed), 3)


if __name__ == "__main__":
    unittest.main()
