"""Synchronous FFmpeg-piped video super-resolution powered by ``sr_vulkan.processRaw``."""

from collections import deque
from fractions import Fraction
import json
import math
from pathlib import Path
import re
import shutil
import subprocess
import sys
import threading
import time
from typing import Any, Callable, Deque, Dict, List, Optional, Sequence, Tuple, Union

if sys.version_info >= (3, 8):
    from typing import TypedDict
else:
    from typing_extensions import TypedDict


class VideoInfo(TypedDict):
    """Probed video stream metadata."""

    width: int
    height: int
    fps: float
    fpsStr: str
    totalFrames: int
    duration: float
    pixFmt: str
    bitDepth: int
    colorPrimaries: str
    colorTrc: str
    colorSpace: str
    colorRange: str
    isHdr: bool
    hasAudio: bool
    hasSubtitles: bool
    rotation: int


class VideoProgress(TypedDict):
    """Structured progress snapshot passed to ``status_callback``."""

    stage: str
    frames: int
    totalFrames: int
    percent: float
    fps: float
    avgFps: float
    elapsed: float
    pausedTime: float
    eta: Optional[float]
    paused: bool
    procTick: float


class VideoUpscaleResult(TypedDict):
    """Result summary returned by ``upscale_video()``."""

    outputPath: str
    frames: int
    totalFrames: int
    inWidth: int
    inHeight: int
    outWidth: int
    outHeight: int
    inBitDepth: int
    procBitDepth: int
    outPixFmt: str
    vcodec: str
    fps: float
    tick: float
    pausedTime: float
    procTick: float
    avgFps: float
    cancelled: bool


class VideoTaskController:
    """Thread-safe pause/resume/cancel controller for ``upscale_video()``.

    Intended to be shared between a UI/control thread and the worker thread running
    ``upscale_video()``. Pausing halts reading the next frame cleanly after the
    current frame completes (natural FFmpeg pipe back-pressure idles both decoder
    and encoder without consuming GPU), and calling ``cancel()`` wakes up a paused
    worker immediately.
    """

    def __init__(self) -> None:
        self._cond = threading.Condition()
        self._paused = False
        self._cancelled = False

    @property
    def is_paused(self) -> bool:
        with self._cond:
            return self._paused

    @property
    def is_cancelled(self) -> bool:
        with self._cond:
            return self._cancelled

    def pause(self) -> None:
        """Request pausing after the current frame completes."""
        with self._cond:
            if not self._cancelled:
                self._paused = True
                self._cond.notify_all()

    def resume(self) -> None:
        """Resume a paused task immediately."""
        with self._cond:
            if self._paused:
                self._paused = False
                self._cond.notify_all()

    def toggle_pause(self) -> bool:
        """Toggle pause state and return the new ``is_paused`` value."""
        with self._cond:
            if self._cancelled:
                return False
            self._paused = not self._paused
            self._cond.notify_all()
            return self._paused

    def cancel(self) -> None:
        """Cancel the task immediately, waking it even if currently paused."""
        with self._cond:
            self._cancelled = True
            self._paused = False
            self._cond.notify_all()

    def wait_if_paused(
        self,
        on_pause_change: Optional[Callable[[bool, float], Optional[bool]]] = None,
    ) -> Tuple[bool, float]:
        """Block while paused and return ``(is_cancelled, paused_seconds)``."""
        paused_duration = 0.0
        pause_start: Optional[float] = None
        notified_paused = False
        with self._cond:
            while self._paused and not self._cancelled:
                if pause_start is None:
                    pause_start = time.monotonic()
                if not notified_paused and on_pause_change is not None:
                    notified_paused = True
                    self._cond.release()
                    try:
                        cont = on_pause_change(True, 0.0)
                    finally:
                        self._cond.acquire()
                    if cont is False:
                        self._cancelled = True
                        self._paused = False
                        self._cond.notify_all()
                        break
                    if not self._paused or self._cancelled:
                        break
                self._cond.wait()
            if pause_start is not None:
                paused_duration = max(0.0, time.monotonic() - pause_start)
            cancelled = self._cancelled
        if notified_paused and not cancelled and on_pause_change is not None:
            cont = on_pause_change(False, paused_duration)
            if cont is False:
                self.cancel()
                cancelled = True
        return cancelled, paused_duration


_HIGH_BIT_PIX_FMTS = (
    "10le", "10be", "12le", "12be", "14le", "14be", "16le", "16be",
    "p010", "p012", "p016", "p210", "p212", "p216", "p410", "p412", "p416",
    "rgb48", "bgr48", "rgba64", "bgra64", "gray10", "gray12", "gray14", "gray16",
    "gbrp10", "gbrp12", "gbrp14", "gbrp16", "xyz12",
)
_HDR_TRCS = ("smpte2084", "arib-std-b67")
_HW_10BIT_P010_ENCODERS = ("nvenc", "qsv", "vaapi", "amf", "mf")
_UNKNOWN_COLOR_VALUES = ("", "unknown", "unspecified", "reserved")


def _infer_bit_depth(pix_fmt: str, bits_per_raw_sample: Any = None) -> int:
    if bits_per_raw_sample is not None:
        try:
            bits = int(bits_per_raw_sample)
            if bits > 0:
                return bits
        except (TypeError, ValueError):
            pass
    fmt = (pix_fmt or "").lower()
    for bits in (16, 14, 12, 10):
        if f"{bits}le" in fmt or f"{bits}be" in fmt or f"p0{bits}" in fmt or f"p2{bits}" in fmt or f"p4{bits}" in fmt:
            return bits
    if fmt.startswith(("rgb48", "bgr48", "rgba64", "bgra64")):
        return 16
    if any(token in fmt for token in _HIGH_BIT_PIX_FMTS):
        return 10
    return 8


def _parse_fps(rate_str: Optional[str]) -> Tuple[float, str]:
    if not rate_str or rate_str in ("0/0", "N/A"):
        return 0.0, ""
    try:
        frac = Fraction(rate_str)
        if frac > 0:
            return float(frac), f"{frac.numerator}/{frac.denominator}"
    except (ValueError, ZeroDivisionError):
        pass
    try:
        val = float(rate_str)
        if val > 0:
            return val, rate_str
    except ValueError:
        pass
    return 0.0, ""


def _resolve_ffprobe(ffmpeg_path: str, ffprobe_path: Optional[Union[str, Path]] = None) -> Optional[str]:
    if ffprobe_path:
        return str(ffprobe_path)
    p = Path(ffmpeg_path)
    if p.name:
        probe_name = p.name.replace("ffmpeg", "ffprobe")
        if probe_name != p.name:
            candidate = p.with_name(probe_name)
            if candidate.is_file():
                return str(candidate)
            if not p.parent or str(p.parent) == ".":
                found = shutil.which(probe_name)
                if found:
                    return found
    return shutil.which("ffprobe")


def _extract_rotation(stream: Dict[str, Any]) -> int:
    tags = stream.get("tags") or {}
    if "rotate" in tags:
        try:
            return int(round(float(tags["rotate"])))
        except (TypeError, ValueError):
            pass
    for sd in stream.get("side_data_list") or []:
        if "rotation" in sd:
            try:
                return int(round(float(sd["rotation"])))
            except (TypeError, ValueError):
                pass
    return 0


def _probe_with_ffmpeg_fallback(ffmpeg_path: str, input_path: str) -> VideoInfo:
    proc = subprocess.run(
        [ffmpeg_path, "-hide_banner", "-i", input_path],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    text = proc.stderr.decode("utf-8", errors="replace")
    video_line = ""
    has_audio = False
    has_subtitles = False
    for line in text.splitlines():
        if "Stream #" in line:
            if "Video:" in line and not video_line:
                video_line = line
            elif "Audio:" in line:
                has_audio = True
            elif "Subtitle:" in line:
                has_subtitles = True
    if not video_line:
        raise RuntimeError(f"Failed to probe video stream via ffmpeg: {text[-1000:]}")

    size_match = re.search(r",\s*(\d{2,5})x(\d{2,5})(?:\s|\[|,)", video_line)
    if not size_match:
        raise RuntimeError(f"Failed to parse video dimensions from ffmpeg output: {video_line}")
    width = int(size_match.group(1))
    height = int(size_match.group(2))

    fps = 30.0
    fps_str = "30"
    fps_match = re.search(r",\s*(\d+(?:\.\d+)?)\s*(?:fps|tbr)\b", video_line)
    if fps_match:
        fps, fps_str = _parse_fps(fps_match.group(1))
        if fps <= 0:
            fps, fps_str = 30.0, "30"

    pix_fmt = "yuv420p"
    pix_match = re.search(r"Video:\s*[^,]+,\s*([a-zA-Z0-9_]+)", video_line)
    if pix_match:
        pix_fmt = pix_match.group(1)

    duration = 0.0
    dur_match = re.search(r"Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)", text)
    if dur_match:
        duration = int(dur_match.group(1)) * 3600 + int(dur_match.group(2)) * 60 + float(dur_match.group(3))
    total_frames = int(round(duration * fps)) if duration > 0 else 0

    bit_depth = _infer_bit_depth(pix_fmt)
    is_hdr = any(k in video_line.lower() for k in ("smpte2084", "arib-std-b67", "bt2020"))
    return VideoInfo(
        width=width,
        height=height,
        fps=fps,
        fpsStr=fps_str,
        totalFrames=total_frames,
        duration=duration,
        pixFmt=pix_fmt,
        bitDepth=bit_depth,
        colorPrimaries="",
        colorTrc="",
        colorSpace="",
        colorRange="",
        isHdr=is_hdr,
        hasAudio=has_audio,
        hasSubtitles=has_subtitles,
        rotation=0,
    )


def probe_video(
    ffmpeg_path: Union[str, Path],
    input_path: Union[str, Path],
    ffprobe_path: Optional[Union[str, Path]] = None,
) -> VideoInfo:
    """Inspect video dimensions, frame rate, bit depth, and color metadata."""
    ffmpeg_str = str(ffmpeg_path)
    input_str = str(input_path)
    probe_bin = _resolve_ffprobe(ffmpeg_str, ffprobe_path)
    if not probe_bin:
        return _probe_with_ffmpeg_fallback(ffmpeg_str, input_str)

    proc = subprocess.run(
        [
            probe_bin,
            "-v", "error",
            "-show_streams",
            "-show_format",
            "-of", "json",
            input_str,
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
    )
    if proc.returncode != 0:
        err = proc.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"ffprobe failed (exit {proc.returncode}): {err}")

    payload = json.loads(proc.stdout.decode("utf-8", errors="replace"))
    streams = payload.get("streams") or []
    fmt_info = payload.get("format") or {}

    video_stream = None
    has_audio = False
    has_subtitles = False
    for stream in streams:
        ctype = stream.get("codec_type")
        if ctype == "video" and video_stream is None:
            video_stream = stream
        elif ctype == "audio":
            has_audio = True
        elif ctype == "subtitle":
            has_subtitles = True

    if video_stream is None:
        raise RuntimeError(f"No video stream found in: {input_str}")

    width = int(video_stream["width"])
    height = int(video_stream["height"])
    rotation = _extract_rotation(video_stream)
    # FFmpeg auto-rotates decoded frames by default when rotation metadata is +/-90 deg.
    if abs(rotation) % 180 == 90:
        width, height = height, width

    fps, fps_str = _parse_fps(video_stream.get("avg_frame_rate"))
    if fps <= 0:
        fps, fps_str = _parse_fps(video_stream.get("r_frame_rate"))
    if fps <= 0:
        fps, fps_str = 30.0, "30"

    duration = 0.0
    for cand in (video_stream.get("duration"), fmt_info.get("duration")):
        if cand is not None:
            try:
                val = float(cand)
                if val > 0:
                    duration = val
                    break
            except (TypeError, ValueError):
                pass

    total_frames = 0
    if video_stream.get("nb_frames") is not None:
        try:
            total_frames = int(video_stream["nb_frames"])
        except (TypeError, ValueError):
            total_frames = 0
    if total_frames <= 0 and duration > 0:
        total_frames = int(round(duration * fps))

    pix_fmt = str(video_stream.get("pix_fmt") or "yuv420p")
    bit_depth = _infer_bit_depth(pix_fmt, video_stream.get("bits_per_raw_sample"))
    color_primaries = str(video_stream.get("color_primaries") or "")
    color_trc = str(video_stream.get("color_transfer") or "")
    color_space = str(video_stream.get("color_space") or "")
    color_range = str(video_stream.get("color_range") or "")
    is_hdr = color_trc.lower() in _HDR_TRCS

    return VideoInfo(
        width=width,
        height=height,
        fps=fps,
        fpsStr=fps_str,
        totalFrames=total_frames,
        duration=duration,
        pixFmt=pix_fmt,
        bitDepth=bit_depth,
        colorPrimaries=color_primaries,
        colorTrc=color_trc,
        colorSpace=color_space,
        colorRange=color_range,
        isHdr=is_hdr,
        hasAudio=has_audio,
        hasSubtitles=has_subtitles,
        rotation=rotation,
    )


def _read_exact(stream: Any, size: int) -> bytes:
    buf = bytearray()
    remaining = size
    while remaining > 0:
        chunk = stream.read(remaining)
        if not chunk:
            break
        buf.extend(chunk)
        remaining -= len(chunk)
    return bytes(buf)


def _drain_stderr(stream: Any, lines: Deque[str]) -> None:
    try:
        while True:
            line = stream.readline()
            if not line:
                break
            lines.append(line.decode("utf-8", errors="replace").rstrip())
    except Exception:
        pass


def _resolve_model_native_scale(sr_mod: Any, model_index: int) -> float:
    if model_index < 0:
        return 1.0
    if hasattr(sr_mod, "getModelList"):
        try:
            for item in sr_mod.getModelList():
                if item.get("index") == model_index or item.get("ttaIndex") == model_index:
                    s = int(item.get("scale", 2))
                    if s > 0:
                        return float(s)
        except Exception:
            pass
    return 2.0


def _ensure_even(val: int) -> int:
    val = max(2, int(val))
    return val if (val % 2 == 0) else (val + 1)


def _default_out_pix_fmt(vcodec: str, proc_bit_depth: int) -> str:
    if proc_bit_depth == 16:
        codec_l = vcodec.lower()
        if any(hw in codec_l for hw in _HW_10BIT_P010_ENCODERS):
            return "p010le"
        return "yuv420p10le"
    return "yuv420p"


def upscale_video(
    ffmpeg_path: Union[str, Path],
    input_path: Union[str, Path],
    output_path: Union[str, Path],
    model_index: Optional[int] = None,
    *,
    scale: float = 0.0,
    width: int = 0,
    height: int = 0,
    tile_size: int = 0,
    bit_depth: Union[int, str] = "auto",
    vcodec: Optional[str] = None,
    crf: Optional[int] = 18,
    preset: Optional[str] = "medium",
    pix_fmt: Optional[str] = None,
    copy_audio: bool = True,
    copy_subtitles: bool = True,
    hdr_mode: str = "auto",
    even_dimensions: bool = True,
    ffprobe_path: Optional[Union[str, Path]] = None,
    extra_input_args: Optional[Sequence[str]] = None,
    extra_output_args: Optional[Sequence[str]] = None,
    progress_callback: Optional[Callable[[int, int, float], Optional[bool]]] = None,
    status_callback: Optional[Callable[[VideoProgress], Optional[bool]]] = None,
    controller: Optional[VideoTaskController] = None,
    callback_interval: float = 0.0,
    cleanup_on_cancel: bool = True,
    sr_module: Any = None,
) -> VideoUpscaleResult:
    """Synchronously upscale a video file by streaming raw RGB frames through FFmpeg pipes.

    Requires ``sr_vulkan.init()`` and ``sr_vulkan.initSet()`` to have been called before
    invoking this function.

    Args:
        ffmpeg_path: Path to the ``ffmpeg`` executable.
        input_path: Path to the source video file.
        output_path: Path to the destination video file.
        model_index: Built-in ``MODEL_*`` constant, custom index from ``registerModel()``,
            or ``< 0`` to resize without SR inference. Defaults to
            ``MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X``.
        scale: Target upscale ratio (> 0). If omitted along with ``width``/``height``,
            uses the selected model's native scale factor.
        width: Optional exact target output width in pixels (must be paired with ``height``).
        height: Optional exact target output height in pixels (must be paired with ``width``).
        tile_size: Optional SR tile size (0 = auto).
        bit_depth: Processing pipe bit depth: ``"auto"`` (uses 16-bit ``rgb48le`` when
            source > 8-bit and ``hdr_mode != "sdr"``, else 8-bit ``rgb24``), ``8``, or ``16``.
        vcodec: Output video encoder (default ``"libx265"`` for 16-bit/10-bit pipeline,
            ``"libx264"`` for 8-bit). Supports hardware encoders like ``"h264_nvenc"`` or
            ``"hevc_nvenc"``.
        crf: Quality factor passed as ``-crf`` (default 18; pass ``None`` to omit, e.g. for
            hardware encoders using ``extra_output_args``).
        preset: Encoder preset passed as ``-preset`` (default ``"medium"``; pass ``None`` to omit).
        pix_fmt: Output video pixel format (default ``"yuv420p"`` for 8-bit,
            ``"yuv420p10le"`` / ``"p010le"`` for 10-bit).
        copy_audio: Stream-copy audio tracks from ``input_path`` (default True).
        copy_subtitles: Stream-copy subtitle tracks from ``input_path`` (default True).
        hdr_mode: ``"auto"`` / ``"passthrough"`` preserves color primaries/transfer/matrix tags;
            ``"sdr"`` tone-maps HDR inputs to BT.709 SDR during decode.
        even_dimensions: Round output width/height to even integers for 4:2:0 codecs (default True).
        ffprobe_path: Optional explicit ``ffprobe`` executable path.
        extra_input_args: Optional extra FFmpeg CLI arguments inserted before ``-i input_path``.
        extra_output_args: Optional extra FFmpeg CLI arguments inserted before ``output_path``.
        progress_callback: Optional ``callback(done_frames, total_frames, avg_fps)``.
            Returning ``False`` cancels processing cleanly.
        status_callback: Optional ``callback(info: VideoProgress)`` receiving a rich
            structured dict (``stage``, ``frames``, ``totalFrames``, ``percent``,
            ``fps``, ``avgFps``, ``elapsed``, ``pausedTime``, ``eta``, ``paused``,
            ``procTick``). Returning ``False`` cancels processing cleanly.
        controller: Optional :class:`VideoTaskController` for thread-safe pause,
            resume, and cancellation from another (e.g. GUI) thread.
        callback_interval: Minimum interval in seconds between consecutive ``"running"``
            progress/status callbacks (default ``0.0`` = every frame). Stage transitions
            (``probing``, ``paused``, ``finalizing``, ``done``, ``cancelled``) are never
            throttled.
        cleanup_on_cancel: When ``True`` (default), remove the incomplete output file
            if the task is cancelled mid-stream.
        sr_module: Optional override for the native ``sr_vulkan`` module (for testing).

    Returns:
        ``VideoUpscaleResult`` dictionary with frame count, dimensions, bit depth, and timing.
    """
    if sr_module is None:
        from . import sr_vulkan as sr_module

    if model_index is None:
        model_index = getattr(sr_module, "MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X")

    if hdr_mode not in ("auto", "passthrough", "sdr"):
        raise ValueError(f"Unsupported hdr_mode: {hdr_mode!r}")

    ffmpeg_str = str(ffmpeg_path)
    input_str = str(input_path)
    output_str = str(output_path)
    min_cb_interval = max(0.0, float(callback_interval))

    frames_done = 0
    proc_tick = 0.0
    paused_time = 0.0
    cancelled = False
    total_frames = 0
    recent_samples: Deque[Tuple[float, int]] = deque(maxlen=30)
    start_time = time.monotonic()
    last_cb_time = -1e9

    def _build_progress(stage: str, paused: bool = False, extra_paused: float = 0.0) -> VideoProgress:
        eff_paused = paused_time + extra_paused
        active_elapsed = max(time.monotonic() - start_time - eff_paused, 0.0)
        avg_fps_val = (frames_done / active_elapsed) if active_elapsed > 1e-6 else 0.0
        if len(recent_samples) >= 2:
            dt = recent_samples[-1][0] - recent_samples[0][0]
            df = recent_samples[-1][1] - recent_samples[0][1]
            inst_fps_val = (df / dt) if dt > 1e-6 else avg_fps_val
        else:
            inst_fps_val = avg_fps_val

        if stage == "done":
            percent_val = 100.0
            eta_val: Optional[float] = 0.0
        elif total_frames > 0:
            percent_val = min(100.0, (frames_done / total_frames) * 100.0)
            remaining = max(0, total_frames - frames_done)
            rate = inst_fps_val if inst_fps_val > 1e-6 else avg_fps_val
            eta_val = (remaining / rate) if (remaining > 0 and rate > 1e-6) else (0.0 if remaining == 0 else None)
        else:
            percent_val = 0.0
            eta_val = None

        return VideoProgress(
            stage=stage,
            frames=frames_done,
            totalFrames=total_frames,
            percent=percent_val,
            fps=inst_fps_val,
            avgFps=avg_fps_val,
            elapsed=active_elapsed,
            pausedTime=eff_paused,
            eta=eta_val,
            paused=paused,
            procTick=proc_tick,
        )

    def _emit_status(stage: str, paused: bool = False, extra_paused: float = 0.0) -> bool:
        if status_callback is None:
            return True
        return status_callback(_build_progress(stage, paused=paused, extra_paused=extra_paused)) is not False

    if controller is not None and controller.is_cancelled:
        _emit_status("cancelled")
        return VideoUpscaleResult(
            outputPath=output_str,
            frames=0,
            totalFrames=0,
            inWidth=0,
            inHeight=0,
            outWidth=0,
            outHeight=0,
            inBitDepth=0,
            procBitDepth=0,
            outPixFmt="",
            vcodec="",
            fps=0.0,
            tick=0.0,
            pausedTime=0.0,
            procTick=0.0,
            avgFps=0.0,
            cancelled=True,
        )

    if not _emit_status("probing"):
        _emit_status("cancelled")
        return VideoUpscaleResult(
            outputPath=output_str,
            frames=0,
            totalFrames=0,
            inWidth=0,
            inHeight=0,
            outWidth=0,
            outHeight=0,
            inBitDepth=0,
            procBitDepth=0,
            outPixFmt="",
            vcodec="",
            fps=0.0,
            tick=0.0,
            pausedTime=0.0,
            procTick=0.0,
            avgFps=0.0,
            cancelled=True,
        )

    info = probe_video(ffmpeg_str, input_str, ffprobe_path=ffprobe_path)
    total_frames = info["totalFrames"]
    in_w = info["width"]
    in_h = info["height"]
    if in_w <= 0 or in_h <= 0:
        raise RuntimeError(f"Invalid probed video dimensions: {in_w}x{in_h}")

    if width > 0 and height > 0:
        out_w, out_h = int(width), int(height)
    else:
        effective_scale = float(scale) if scale and scale > 0 else _resolve_model_native_scale(sr_module, int(model_index))
        out_w = int(math.ceil(in_w * effective_scale))
        out_h = int(math.ceil(in_h * effective_scale))

    if bit_depth == "auto":
        proc_bit_depth = 16 if (info["bitDepth"] > 8 and hdr_mode != "sdr") else 8
    elif bit_depth in (8, 16):
        proc_bit_depth = int(bit_depth)
    else:
        raise ValueError(f"bit_depth must be 'auto', 8, or 16; got {bit_depth!r}")

    out_vcodec = vcodec or ("libx265" if proc_bit_depth == 16 else "libx264")
    out_pix_fmt = pix_fmt or _default_out_pix_fmt(out_vcodec, proc_bit_depth)

    if even_dimensions and any(tag in out_pix_fmt.lower() for tag in ("420", "nv12", "p010", "p012", "p016")):
        out_w = _ensure_even(out_w)
        out_h = _ensure_even(out_h)

    pipe_pix_fmt = "rgb48le" if proc_bit_depth == 16 else "rgb24"
    bytes_per_sample = 2 if proc_bit_depth == 16 else 1
    in_frame_bytes = in_w * in_h * 3 * bytes_per_sample

    dec_cmd: List[str] = [ffmpeg_str, "-hide_banner", "-v", "error"]
    if extra_input_args:
        dec_cmd.extend(str(a) for a in extra_input_args)
    dec_cmd.extend(["-i", input_str])
    if hdr_mode == "sdr" and info["isHdr"]:
        dec_cmd.extend([
            "-vf",
            f"zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,"
            f"tonemap=tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,format={pipe_pix_fmt}",
        ])
    dec_cmd.extend([
        "-r", info["fpsStr"],
        "-f", "rawvideo",
        "-pix_fmt", pipe_pix_fmt,
        "pipe:1",
    ])

    enc_cmd: List[str] = [
        ffmpeg_str, "-hide_banner", "-v", "error", "-y",
        "-f", "rawvideo",
        "-pix_fmt", pipe_pix_fmt,
        "-s", f"{out_w}x{out_h}",
        "-r", info["fpsStr"],
        "-i", "pipe:0",
        "-i", input_str,
        "-map", "0:v:0",
    ]
    if copy_audio and info["hasAudio"]:
        enc_cmd.extend(["-map", "1:a?", "-c:a", "copy"])
    if copy_subtitles and info["hasSubtitles"]:
        ext = Path(output_str).suffix.lower()
        sub_codec = "mov_text" if ext in (".mp4", ".m4v", ".mov") else "copy"
        enc_cmd.extend(["-map", "1:s?", "-c:s", sub_codec])

    enc_cmd.extend(["-c:v", out_vcodec, "-pix_fmt", out_pix_fmt])
    if preset is not None and preset != "":
        enc_cmd.extend(["-preset", str(preset)])
    if crf is not None:
        enc_cmd.extend(["-crf", str(crf)])

    if hdr_mode == "sdr" and info["isHdr"]:
        enc_cmd.extend([
            "-color_primaries", "bt709",
            "-color_trc", "bt709",
            "-colorspace", "bt709",
            "-color_range", "tv",
        ])
    else:
        if info["colorPrimaries"].lower() not in _UNKNOWN_COLOR_VALUES:
            enc_cmd.extend(["-color_primaries", info["colorPrimaries"]])
        if info["colorTrc"].lower() not in _UNKNOWN_COLOR_VALUES:
            enc_cmd.extend(["-color_trc", info["colorTrc"]])
        if info["colorSpace"].lower() not in _UNKNOWN_COLOR_VALUES:
            enc_cmd.extend(["-colorspace", info["colorSpace"]])
        if info["colorRange"].lower() not in _UNKNOWN_COLOR_VALUES:
            enc_cmd.extend(["-color_range", info["colorRange"]])

    if extra_output_args:
        enc_cmd.extend(str(a) for a in extra_output_args)
    enc_cmd.append(output_str)

    out_parent = Path(output_str).parent
    if out_parent and str(out_parent) not in ("", "."):
        out_parent.mkdir(parents=True, exist_ok=True)

    # Reset active timing after probing completes
    start_time = time.monotonic()

    if controller is not None:
        def _on_pre_pause_change(is_paused: bool, delta: float) -> Optional[bool]:
            return _emit_status("paused" if is_paused else "running", paused=is_paused, extra_paused=delta)

        is_cancelled_now, delta_paused = controller.wait_if_paused(on_pause_change=_on_pre_pause_change)
        paused_time += delta_paused
        if is_cancelled_now:
            _emit_status("cancelled")
            return VideoUpscaleResult(
                outputPath=output_str,
                frames=0,
                totalFrames=total_frames,
                inWidth=in_w,
                inHeight=in_h,
                outWidth=out_w,
                outHeight=out_h,
                inBitDepth=info["bitDepth"],
                procBitDepth=proc_bit_depth,
                outPixFmt=out_pix_fmt,
                vcodec=out_vcodec,
                fps=info["fps"],
                tick=0.0,
                pausedTime=paused_time,
                procTick=0.0,
                avgFps=0.0,
                cancelled=True,
            )

    dec_stderr: Deque[str] = deque(maxlen=200)
    enc_stderr: Deque[str] = deque(maxlen=200)
    dec_proc = subprocess.Popen(
        dec_cmd,
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=in_frame_bytes,
    )
    enc_proc = None
    dec_err_thread = threading.Thread(target=_drain_stderr, args=(dec_proc.stderr, dec_stderr), daemon=True)
    enc_err_thread = None
    dec_err_thread.start()

    try:
        enc_proc = subprocess.Popen(
            enc_cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            bufsize=out_w * out_h * 3 * bytes_per_sample,
        )
        enc_err_thread = threading.Thread(target=_drain_stderr, args=(enc_proc.stderr, enc_stderr), daemon=True)
        enc_err_thread.start()

        assert dec_proc.stdout is not None and enc_proc.stdin is not None
        while True:
            if controller is not None:
                def _on_pause_change(is_paused: bool, delta: float) -> Optional[bool]:
                    return _emit_status("paused" if is_paused else "running", paused=is_paused, extra_paused=delta)

                is_cancelled_now, delta_paused = controller.wait_if_paused(on_pause_change=_on_pause_change)
                paused_time += delta_paused
                if is_cancelled_now:
                    cancelled = True
                    break

            raw_in = _read_exact(dec_proc.stdout, in_frame_bytes)
            if not raw_in:
                break
            if len(raw_in) < in_frame_bytes:
                break

            res = sr_module.processRaw(
                raw_in,
                in_w,
                in_h,
                3,
                int(model_index),
                outWidth=out_w,
                outHeight=out_h,
                bitDepth=proc_bit_depth,
                tileSize=int(tile_size),
            )
            if not res or not res.get("data"):
                err_msg = (res.get("error") if isinstance(res, dict) else "") or sr_module.getLastError()
                raise RuntimeError(f"processRaw failed at frame {frames_done}: {err_msg}")

            proc_tick += float(res.get("procTick", 0.0))
            try:
                enc_proc.stdin.write(res["data"])
            except BrokenPipeError as exc:
                raise RuntimeError("FFmpeg encoder pipe closed unexpectedly") from exc

            frames_done += 1
            now = time.monotonic()
            active_elapsed = max(now - start_time - paused_time, 1e-6)
            recent_samples.append((active_elapsed, frames_done))

            should_notify = (
                min_cb_interval <= 0.0
                or frames_done == 1
                or (total_frames > 0 and frames_done >= total_frames)
                or (now - last_cb_time) >= min_cb_interval
            )
            if should_notify and (progress_callback is not None or status_callback is not None):
                last_cb_time = now
                if progress_callback is not None:
                    cont = progress_callback(frames_done, total_frames, frames_done / active_elapsed)
                    if cont is False:
                        cancelled = True
                        break
                if status_callback is not None:
                    if not _emit_status("running", paused=False):
                        cancelled = True
                        break

        if not cancelled:
            _emit_status("finalizing")
            try:
                enc_proc.stdin.close()
            except Exception:
                pass
            enc_rc = enc_proc.wait()
            dec_rc = dec_proc.wait()
            dec_err_thread.join(timeout=2.0)
            enc_err_thread.join(timeout=2.0)
            if dec_rc != 0:
                raise RuntimeError(f"FFmpeg decoder failed (exit {dec_rc}): {' | '.join(dec_stderr)}")
            if enc_rc != 0:
                raise RuntimeError(f"FFmpeg encoder failed (exit {enc_rc}): {' | '.join(enc_stderr)}")
    except Exception:
        for proc in (dec_proc, enc_proc):
            if proc is not None and proc.poll() is None:
                try:
                    proc.terminate()
                except Exception:
                    pass
        for proc in (dec_proc, enc_proc):
            if proc is not None:
                try:
                    proc.wait(timeout=5.0)
                except Exception:
                    try:
                        proc.kill()
                        proc.wait(timeout=2.0)
                    except Exception:
                        pass
        dec_err_thread.join(timeout=1.0)
        if enc_err_thread is not None:
            enc_err_thread.join(timeout=1.0)
        raise
    finally:
        if cancelled:
            for proc in (dec_proc, enc_proc):
                if proc is not None and proc.poll() is None:
                    try:
                        proc.terminate()
                    except Exception:
                        pass
            for proc in (dec_proc, enc_proc):
                if proc is not None:
                    try:
                        proc.wait(timeout=5.0)
                    except Exception:
                        try:
                            proc.kill()
                        except Exception:
                            pass
        for stream in (
            dec_proc.stdout,
            dec_proc.stderr,
            enc_proc.stdin if enc_proc is not None else None,
            enc_proc.stderr if enc_proc is not None else None,
        ):
            if stream is not None:
                try:
                    stream.close()
                except Exception:
                    pass
        if cancelled and cleanup_on_cancel and enc_proc is not None:
            try:
                out_file = Path(output_str)
                if out_file.is_file():
                    out_file.unlink()
            except OSError:
                pass

    total_tick = max(time.monotonic() - start_time - paused_time, 0.0)
    avg_fps = frames_done / total_tick if total_tick > 0 else 0.0
    _emit_status("cancelled" if cancelled else "done")
    return VideoUpscaleResult(
        outputPath=output_str,
        frames=frames_done,
        totalFrames=total_frames,
        inWidth=in_w,
        inHeight=in_h,
        outWidth=out_w,
        outHeight=out_h,
        inBitDepth=info["bitDepth"],
        procBitDepth=proc_bit_depth,
        outPixFmt=out_pix_fmt,
        vcodec=out_vcodec,
        fps=info["fps"],
        tick=total_tick,
        pausedTime=paused_time,
        procTick=proc_tick,
        avgFps=avg_fps,
        cancelled=cancelled,
    )
