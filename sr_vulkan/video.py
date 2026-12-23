"""Synchronous FFmpeg-piped video super-resolution powered by ``sr_vulkan.processRaw``."""

from collections import deque
from dataclasses import dataclass
from fractions import Fraction
import hashlib
import json
import logging
import math
import os
from pathlib import Path
import re
import shutil
import signal
import subprocess
import sys
import threading
import time
from typing import Any, Callable, Deque, Dict, List, Optional, Sequence, Tuple, Union

if sys.version_info >= (3, 8):
    from typing import Literal, TypedDict
else:
    from typing_extensions import Literal, TypedDict

logger = logging.getLogger("sr_vulkan.video")

_UNSET: Any = object()


class FfprobeNotFoundError(RuntimeError):
    """Raised when ``ffprobe`` is required but cannot be located."""


class VfrConfirmationRequiredError(RuntimeError):
    """Raised when a variable-frame-rate input requires explicit CFR conversion approval."""


class IncompatibleSubtitleError(RuntimeError):
    """Raised when an output container cannot mux bitmap subtitles under ``strict`` policy."""


class ManifestMismatchError(RuntimeError):
    """Raised when an existing segmented work manifest does not match source or parameters."""


class FfmpegCapabilities(TypedDict):
    """Probed FFmpeg/FFprobe availability and encoder/filter capabilities."""

    available: bool
    ffmpegPath: str
    ffprobePath: str
    version: str
    hwEncoders: List[str]
    hasZscale: bool
    error: str


class VideoInfo(TypedDict):
    """Probed video stream metadata."""

    width: int
    height: int
    fps: float
    fpsStr: str
    rFpsStr: str
    startTimeStr: str
    totalFrames: int
    duration: float
    pixFmt: str
    bitDepth: int
    colorPrimaries: str
    colorTrc: str
    colorSpace: str
    colorRange: str
    isHdr: bool
    isVfr: bool
    hasAudio: bool
    hasSubtitles: bool
    subtitleStreams: List[Dict[str, Any]]
    rotation: int
    usedFfprobe: bool


class VideoSegmentInfo(TypedDict):
    """Committed segment metadata reported via ``on_segment_committed``."""

    index: int
    startFrame: int
    actualFrames: int
    filePath: str
    bytes: int
    isFinal: bool
    elapsed: float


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
    segmentIndex: int
    totalSegments: int


class VideoUpscaleResult(TypedDict):
    """Result summary returned by ``upscale_video()`` and ``upscale_video_segmented()``."""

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
    paused: bool


@dataclass(frozen=True)
class VideoEncodeConfig:
    """Immutable video super-resolution & encoding parameters."""

    scale: float = 0.0
    width: int = 0
    height: int = 0
    tile_size: int = 0
    bit_depth: Union[int, str] = "auto"
    vcodec: Optional[str] = None
    crf: Any = _UNSET
    preset: Any = _UNSET
    pix_fmt: Optional[str] = None
    copy_audio: bool = True
    audio_codec: str = "copy"
    copy_subtitles: bool = True
    subtitle_policy: str = "strict"
    hdr_mode: str = "auto"
    even_dimensions: bool = True
    extra_input_args: Optional[Sequence[str]] = None
    extra_output_args: Optional[Sequence[str]] = None


@dataclass(frozen=True)
class SegmentConfig:
    """Immutable segmentation and resume policy parameters."""

    segment_seconds: float = 30.0
    max_segment_frames: int = 600
    max_segment_wall_s: float = 120.0
    allow_vfr_to_cfr: bool = False
    resume: bool = True
    model_identity: Optional[str] = None


class VideoTaskController:
    """Thread-safe pause/resume/cancel/graceful-stop controller for video upscaling.

    - ``pause()`` / ``resume()``: In-place suspension used by single-stream ``upscale_video()``.
    - ``request_graceful_stop()``: Orthogonal graceful segment-seal pause used by
      ``upscale_video_segmented()`` so the active segment is cleanly flushed and committed
      before releasing FFmpeg and returning ``paused=True``.
    - ``cancel()``: Immediate abort waking any paused worker.
    """

    def __init__(self) -> None:
        self._cond = threading.Condition()
        self._paused = False
        self._cancelled = False
        self._graceful_stop = False

    @property
    def is_paused(self) -> bool:
        with self._cond:
            return self._paused

    @property
    def is_cancelled(self) -> bool:
        with self._cond:
            return self._cancelled

    @property
    def is_graceful_stop(self) -> bool:
        with self._cond:
            return self._graceful_stop

    def pause(self) -> None:
        """Request in-place pausing after the current frame completes."""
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

    def request_graceful_stop(self) -> None:
        """Request sealing the current segment and stopping cleanly with ``paused=True``."""
        with self._cond:
            if not self._cancelled:
                self._graceful_stop = True
                self._cond.notify_all()

    def cancel(self) -> None:
        """Cancel the task immediately, waking it even if currently paused."""
        with self._cond:
            self._cancelled = True
            self._paused = False
            self._graceful_stop = False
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
_HW_ENCODER_SUFFIXES = ("_nvenc", "_qsv", "_amf", "_vaapi", "_mf", "_videotoolbox")
_KNOWN_HW_ENCODERS = (
    "h264_nvenc", "hevc_nvenc",
    "h264_qsv", "hevc_qsv",
    "h264_amf", "hevc_amf",
    "h264_vaapi", "hevc_vaapi",
    "h264_mf", "hevc_mf",
    "h264_videotoolbox", "hevc_videotoolbox",
)
_UNKNOWN_COLOR_VALUES = ("", "unknown", "unspecified", "reserved")
_BITMAP_SUBTITLE_CODECS = frozenset({
    "hdmv_pgs_subtitle",
    "dvd_subtitle",
    "dvb_subtitle",
    "xsub",
    "dvb_teletext",
})
_MP4_LIKE_EXTENSIONS = frozenset({".mp4", ".m4v", ".mov"})


def _subprocess_kwargs(long_running: bool = False) -> Dict[str, Any]:
    """Return cross-platform subprocess isolation kwargs.

    On Windows, suppresses console window flashing via ``CREATE_NO_WINDOW``.
    On POSIX, puts long-running FFmpeg processes into a dedicated session/process group.
    """
    if os.name == "nt":
        return {"creationflags": getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000)}
    if long_running:
        return {"start_new_session": True}
    return {}


def _terminate_process_tree(proc: Any, kill: bool = False) -> None:
    """Terminate or kill a subprocess (and its POSIX process group when available)."""
    if proc is None:
        return
    if os.name != "nt":
        pid = getattr(proc, "pid", None)
        if isinstance(pid, int) and pid > 0:
            try:
                pgid = os.getpgid(pid)
                os.killpg(pgid, signal.SIGKILL if kill else signal.SIGTERM)
                return
            except Exception:
                pass
    try:
        if kill:
            proc.kill()
        else:
            proc.terminate()
    except Exception:
        pass


def _stop_processes(procs: Sequence[Any], timeout: float = 5.0) -> None:
    for proc in procs:
        if proc is not None and proc.poll() is None:
            _terminate_process_tree(proc, kill=False)
    for proc in procs:
        if proc is not None:
            try:
                proc.wait(timeout=timeout)
            except Exception:
                _terminate_process_tree(proc, kill=True)
                try:
                    proc.wait(timeout=2.0)
                except Exception:
                    pass


def _is_hw_encoder(vcodec: str) -> bool:
    codec_l = (vcodec or "").lower()
    return any(codec_l.endswith(sfx) for sfx in _HW_ENCODER_SUFFIXES)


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
            frac = Fraction(val).limit_denominator(100000)
            return val, f"{frac.numerator}/{frac.denominator}"
    except ValueError:
        pass
    return 0.0, ""


def _parse_rational_str(val: Any, default: str = "0/1") -> str:
    if val is None:
        return default
    raw = str(val).strip()
    if not raw or raw in ("N/A", "0/0"):
        return default
    try:
        frac = Fraction(raw).limit_denominator(1000000)
        return f"{frac.numerator}/{frac.denominator}"
    except (ValueError, ZeroDivisionError):
        return default


def _parse_time_base(tb_str: Any) -> float:
    if not tb_str:
        return 0.0
    try:
        frac = Fraction(str(tb_str))
        if frac > 0:
            return float(frac)
    except (ValueError, ZeroDivisionError):
        pass
    return 0.0


def _resolve_ffmpeg_and_ffprobe(
    ffmpeg_dir_or_path: Optional[Union[str, Path]] = None,
) -> Tuple[Optional[str], Optional[str]]:
    exe_ext = ".exe" if os.name == "nt" else ""
    ffmpeg_bin: Optional[str] = None
    ffprobe_bin: Optional[str] = None

    if ffmpeg_dir_or_path:
        p = Path(ffmpeg_dir_or_path)
        if p.is_file():
            ffmpeg_bin = str(p)
            probe_name = p.name.replace("ffmpeg", "ffprobe")
            if probe_name != p.name:
                cand = p.with_name(probe_name)
                if cand.is_file():
                    ffprobe_bin = str(cand)
        elif p.is_dir():
            for base in (p, p / "bin"):
                cand_ff = base / f"ffmpeg{exe_ext}"
                if cand_ff.is_file():
                    ffmpeg_bin = str(cand_ff)
                    cand_fp = base / f"ffprobe{exe_ext}"
                    if cand_fp.is_file():
                        ffprobe_bin = str(cand_fp)
                    break
        else:
            # Might be a command name on PATH (e.g., "ffmpeg")
            found = shutil.which(str(ffmpeg_dir_or_path))
            if found:
                ffmpeg_bin = found
    else:
        ffmpeg_bin = shutil.which("ffmpeg")

    if ffmpeg_bin and not ffprobe_bin:
        ffprobe_bin = _resolve_ffprobe(ffmpeg_bin, None)
    return ffmpeg_bin, ffprobe_bin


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


def probe_ffmpeg_capabilities(
    ffmpeg_dir_or_path: Optional[Union[str, Path]] = None,
) -> FfmpegCapabilities:
    """Locate ``ffmpeg``/``ffprobe`` and probe version, hardware encoders, and ``zscale`` support."""
    ffmpeg_bin, ffprobe_bin = _resolve_ffmpeg_and_ffprobe(ffmpeg_dir_or_path)
    if not ffmpeg_bin:
        return FfmpegCapabilities(
            available=False,
            ffmpegPath="",
            ffprobePath=ffprobe_bin or "",
            version="",
            hwEncoders=[],
            hasZscale=False,
            error="ffmpeg executable not found",
        )

    kw = _subprocess_kwargs(long_running=False)
    try:
        ver_proc = subprocess.run(
            [ffmpeg_bin, "-hide_banner", "-version"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            **kw,
        )
    except OSError as exc:
        return FfmpegCapabilities(
            available=False,
            ffmpegPath=ffmpeg_bin,
            ffprobePath=ffprobe_bin or "",
            version="",
            hwEncoders=[],
            hasZscale=False,
            error=str(exc),
        )

    if ver_proc.returncode != 0:
        err = ver_proc.stderr.decode("utf-8", errors="replace").strip()
        return FfmpegCapabilities(
            available=False,
            ffmpegPath=ffmpeg_bin,
            ffprobePath=ffprobe_bin or "",
            version="",
            hwEncoders=[],
            hasZscale=False,
            error=err or f"ffmpeg -version exited with code {ver_proc.returncode}",
        )

    ver_out = ver_proc.stdout.decode("utf-8", errors="replace")
    version = ""
    if ver_out:
        first_line = ver_out.splitlines()[0].strip()
        m = re.search(r"ffmpeg\s+version\s+(\S+)", first_line, re.IGNORECASE)
        version = m.group(1) if m else first_line

    hw_encoders: List[str] = []
    try:
        enc_proc = subprocess.run(
            [ffmpeg_bin, "-hide_banner", "-encoders"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            **kw,
        )
        if enc_proc.returncode == 0:
            enc_text = enc_proc.stdout.decode("utf-8", errors="replace")
            for enc in _KNOWN_HW_ENCODERS:
                if re.search(rf"\b{re.escape(enc)}\b", enc_text):
                    hw_encoders.append(enc)
    except OSError:
        pass

    has_zscale = False
    try:
        flt_proc = subprocess.run(
            [ffmpeg_bin, "-hide_banner", "-filters"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            **kw,
        )
        if flt_proc.returncode == 0:
            flt_text = flt_proc.stdout.decode("utf-8", errors="replace")
            has_zscale = bool(re.search(r"\bzscale\b", flt_text))
    except OSError:
        pass

    return FfmpegCapabilities(
        available=True,
        ffmpegPath=ffmpeg_bin,
        ffprobePath=ffprobe_bin or "",
        version=version,
        hwEncoders=hw_encoders,
        hasZscale=has_zscale,
        error="",
    )


def _check_zscale_filter(ffmpeg_bin: str) -> None:
    """Verify ``zscale`` filter exists when running against a real FFmpeg binary."""
    try:
        proc = subprocess.run(
            [ffmpeg_bin, "-hide_banner", "-filters"],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            **_subprocess_kwargs(long_running=False),
        )
    except OSError:
        return
    if proc.returncode == 0:
        out = proc.stdout.decode("utf-8", errors="replace")
        if out and not re.search(r"\bzscale\b", out):
            raise RuntimeError("FFmpeg build does not include the 'zscale' filter required for HDR-to-SDR tonemapping")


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


def _detect_vfr_from_packets(
    probe_bin: str,
    input_str: str,
    fps: float,
    time_base: float,
) -> Optional[bool]:
    """Sample up to 120 ``v:0`` packets, sort PTS ascending, and check delta jitter."""
    try:
        proc = subprocess.run(
            [
                probe_bin,
                "-v", "error",
                "-select_streams", "v:0",
                "-show_entries", "packet=pts_time",
                "-read_intervals", "%+#120",
                "-of", "json",
                input_str,
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            **_subprocess_kwargs(long_running=False),
        )
    except OSError:
        return None
    if proc.returncode != 0:
        return None
    try:
        payload = json.loads(proc.stdout.decode("utf-8", errors="replace"))
    except (ValueError, TypeError):
        return None
    packets = payload.get("packets")
    if not isinstance(packets, list) or len(packets) < 3:
        return None

    pts_values: List[float] = []
    for pkt in packets:
        if not isinstance(pkt, dict):
            continue
        raw_pts = pkt.get("pts_time")
        if raw_pts is None or raw_pts == "N/A":
            continue
        try:
            pts_values.append(float(raw_pts))
        except (TypeError, ValueError):
            continue

    if len(pts_values) < 3:
        return None

    pts_values.sort()
    deltas = [b - a for a, b in zip(pts_values, pts_values[1:]) if (b - a) > 1e-9]
    if len(deltas) < 2:
        return None

    expected_dt = (1.0 / fps) if fps > 0 else sorted(deltas)[len(deltas) // 2]
    tol = max(0.002, 2.0 * max(0.0, time_base), 0.05 * expected_dt)
    abnormal = sum(1 for d in deltas if abs(d - expected_dt) > tol)
    return (abnormal / float(len(deltas))) > 0.05


def _probe_with_ffmpeg_fallback(ffmpeg_path: str, input_path: str) -> VideoInfo:
    proc = subprocess.run(
        [ffmpeg_path, "-hide_banner", "-i", input_path],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        **_subprocess_kwargs(long_running=False),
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
    fps_str = "30/1"
    fps_match = re.search(r",\s*(\d+(?:\.\d+)?)\s*(?:fps|tbr)\b", video_line)
    if fps_match:
        fps, fps_str = _parse_fps(fps_match.group(1))
        if fps <= 0:
            fps, fps_str = 30.0, "30/1"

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
        rFpsStr=fps_str,
        startTimeStr="0/1",
        totalFrames=total_frames,
        duration=duration,
        pixFmt=pix_fmt,
        bitDepth=bit_depth,
        colorPrimaries="",
        colorTrc="",
        colorSpace="",
        colorRange="",
        isHdr=is_hdr,
        isVfr=False,
        hasAudio=has_audio,
        hasSubtitles=has_subtitles,
        subtitleStreams=[],
        rotation=0,
        usedFfprobe=False,
    )


def probe_video(
    ffmpeg_path: Union[str, Path],
    input_path: Union[str, Path],
    ffprobe_path: Optional[Union[str, Path]] = None,
    *,
    require_ffprobe: bool = False,
) -> VideoInfo:
    """Inspect video dimensions, frame rate, VFR status, bit depth, subtitles, and color metadata."""
    ffmpeg_str = str(ffmpeg_path)
    input_str = str(input_path)
    probe_bin = _resolve_ffprobe(ffmpeg_str, ffprobe_path)
    if not probe_bin:
        if require_ffprobe:
            raise FfprobeNotFoundError("ffprobe executable not found; required for accurate video probing")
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
        **_subprocess_kwargs(long_running=False),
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
    subtitle_streams: List[Dict[str, Any]] = []
    sub_ordinal = 0
    for stream in streams:
        ctype = stream.get("codec_type")
        if ctype == "video" and video_stream is None:
            video_stream = stream
        elif ctype == "audio":
            has_audio = True
        elif ctype == "subtitle":
            has_subtitles = True
            tags = stream.get("tags") or {}
            subtitle_streams.append({
                "index": int(stream.get("index", sub_ordinal)),
                "subIndex": sub_ordinal,
                "codecName": str(stream.get("codec_name") or "").lower(),
                "language": str(tags.get("language") or ""),
            })
            sub_ordinal += 1

    if video_stream is None:
        raise RuntimeError(f"No video stream found in: {input_str}")

    width = int(video_stream["width"])
    height = int(video_stream["height"])
    rotation = _extract_rotation(video_stream)
    # FFmpeg auto-rotates decoded frames by default when rotation metadata is +/-90 deg.
    if abs(rotation) % 180 == 90:
        width, height = height, width

    avg_fps, avg_fps_str = _parse_fps(video_stream.get("avg_frame_rate"))
    r_fps, r_fps_str = _parse_fps(video_stream.get("r_frame_rate"))
    if avg_fps > 0:
        fps, fps_str = avg_fps, avg_fps_str
    elif r_fps > 0:
        fps, fps_str = r_fps, r_fps_str
    else:
        fps, fps_str = 30.0, "30/1"
    if not r_fps_str:
        r_fps_str = fps_str

    raw_start = video_stream.get("start_time")
    if raw_start is None or str(raw_start).strip() in ("", "N/A"):
        raw_start = fmt_info.get("start_time")
    start_time_str = _parse_rational_str(raw_start, default="0/1")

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

    time_base = _parse_time_base(video_stream.get("time_base"))
    pkt_vfr = _detect_vfr_from_packets(probe_bin, input_str, fps, time_base)
    if pkt_vfr is not None:
        is_vfr = pkt_vfr
    else:
        is_vfr = bool(
            avg_fps > 0
            and r_fps > 0
            and abs(avg_fps - r_fps) / max(avg_fps, r_fps) > 0.02
        )

    return VideoInfo(
        width=width,
        height=height,
        fps=fps,
        fpsStr=fps_str,
        rFpsStr=r_fps_str,
        startTimeStr=start_time_str,
        totalFrames=total_frames,
        duration=duration,
        pixFmt=pix_fmt,
        bitDepth=bit_depth,
        colorPrimaries=color_primaries,
        colorTrc=color_trc,
        colorSpace=color_space,
        colorRange=color_range,
        isHdr=is_hdr,
        isVfr=is_vfr,
        hasAudio=has_audio,
        hasSubtitles=has_subtitles,
        subtitleStreams=subtitle_streams,
        rotation=rotation,
        usedFfprobe=True,
    )


def _probe_audio_start_time(probe_bin: str, input_str: str) -> Optional[Fraction]:
    """Return the first audio stream's start_time as an exact Fraction, or None."""
    try:
        proc = subprocess.run(
            [
                probe_bin,
                "-v", "error",
                "-select_streams", "a:0",
                "-show_entries", "stream=start_time",
                "-of", "json",
                input_str,
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            **_subprocess_kwargs(long_running=False),
        )
        if proc.returncode != 0:
            return None
        payload = json.loads(proc.stdout.decode("utf-8", errors="replace"))
        streams = payload.get("streams") or []
        if not streams:
            return None
        raw = streams[0].get("start_time")
        if raw is None or str(raw).strip() in ("", "N/A"):
            return None
        return Fraction(str(raw)).limit_denominator(1000000)
    except Exception:
        return None


def _probe_segment_frame_count(probe_bin: str, seg_path: str) -> int:
    """Verify a sealed segment file with ``ffprobe`` and return its actual video frame count."""
    proc = subprocess.run(
        [
            probe_bin,
            "-v", "error",
            "-select_streams", "v:0",
            "-count_packets",
            "-show_entries", "stream=nb_read_packets,nb_frames",
            "-of", "json",
            seg_path,
        ],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        **_subprocess_kwargs(long_running=False),
    )
    if proc.returncode != 0:
        err = proc.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"ffprobe segment verification failed for {seg_path}: {err}")
    payload = json.loads(proc.stdout.decode("utf-8", errors="replace"))
    streams = payload.get("streams") or []
    if not streams:
        raise RuntimeError(f"Segment contains no video stream: {seg_path}")
    st = streams[0]
    for key in ("nb_read_packets", "nb_frames"):
        raw = st.get(key)
        if raw is not None and str(raw) not in ("", "N/A"):
            try:
                val = int(raw)
                if val >= 0:
                    return val
            except (TypeError, ValueError):
                pass
    raise RuntimeError(f"Could not determine frame count for segment: {seg_path}")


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


def _normalize_hdr_mode(hdr_mode: str) -> str:
    if hdr_mode == "preserve":
        return "passthrough"
    if hdr_mode not in ("auto", "passthrough", "sdr"):
        raise ValueError(f"Unsupported hdr_mode: {hdr_mode!r}")
    return hdr_mode


def _append_color_tags(cmd: List[str], info: VideoInfo, hdr_mode: str) -> None:
    if hdr_mode == "sdr" and info["isHdr"]:
        cmd.extend([
            "-color_primaries", "bt709",
            "-color_trc", "bt709",
            "-colorspace", "bt709",
            "-color_range", "tv",
        ])
    else:
        if info["colorPrimaries"].lower() not in _UNKNOWN_COLOR_VALUES:
            cmd.extend(["-color_primaries", info["colorPrimaries"]])
        if info["colorTrc"].lower() not in _UNKNOWN_COLOR_VALUES:
            cmd.extend(["-color_trc", info["colorTrc"]])
        if info["colorSpace"].lower() not in _UNKNOWN_COLOR_VALUES:
            cmd.extend(["-colorspace", info["colorSpace"]])
        if info["colorRange"].lower() not in _UNKNOWN_COLOR_VALUES:
            cmd.extend(["-color_range", info["colorRange"]])


def _append_encoder_quality_and_gop(
    cmd: List[str],
    vcodec: str,
    crf: Any,
    preset: Any,
    closed_gop_frames: Optional[int] = None,
) -> None:
    codec_l = vcodec.lower()
    is_hw = _is_hw_encoder(codec_l)

    if preset is _UNSET:
        if not is_hw:
            cmd.extend(["-preset", "medium"])
    elif preset is not None and str(preset) != "":
        if not is_hw or codec_l.endswith(("_nvenc", "_qsv")):
            cmd.extend(["-preset", str(preset)])

    if crf is _UNSET:
        if not is_hw:
            cmd.extend(["-crf", "18"])
    elif crf is not None:
        q = str(crf)
        if codec_l.endswith("_nvenc"):
            cmd.extend(["-rc", "vbr", "-cq", q])
        elif codec_l.endswith("_qsv"):
            cmd.extend(["-global_quality", q])
        elif codec_l.endswith("_amf"):
            cmd.extend(["-rc", "cqp", "-qp_i", q, "-qp_p", q])
        elif codec_l.endswith("_vaapi"):
            cmd.extend(["-qp", q])
        elif codec_l.endswith("_mf"):
            cmd.extend(["-rate_control", "quality", "-quality", q])
        elif codec_l.endswith("_videotoolbox"):
            cmd.extend(["-q:v", q])
        else:
            cmd.extend(["-crf", q])

    if closed_gop_frames is not None and closed_gop_frames > 0:
        k = str(int(closed_gop_frames))
        if codec_l == "libx264":
            cmd.extend(["-g", k, "-keyint_min", k, "-sc_threshold", "0", "-flags", "+cgop"])
        elif codec_l == "libx265":
            cmd.extend(["-g", k, "-keyint_min", k, "-x265-params", "open-gop=0:scenecut=0"])
        elif codec_l.endswith("_nvenc"):
            cmd.extend(["-g", k, "-no-scenecut", "1", "-strict_gop", "1"])
        elif codec_l.endswith(("_qsv", "_vaapi")):
            cmd.extend(["-g", k, "-idr_interval", "0"])
        else:
            cmd.extend(["-g", k])


def _resolve_subtitle_args(
    output_str: str,
    info: VideoInfo,
    copy_subtitles: bool,
    subtitle_policy: str = "strict",
) -> List[str]:
    if not copy_subtitles or not info["hasSubtitles"]:
        return []
    if subtitle_policy not in ("strict", "skip_incompatible"):
        raise ValueError(f"Unsupported subtitle_policy: {subtitle_policy!r}")

    ext = Path(output_str).suffix.lower()
    if ext not in _MP4_LIKE_EXTENSIONS:
        return ["-map", "1:s?", "-c:s", "copy"]

    sub_streams = info.get("subtitleStreams") or []
    if not sub_streams:
        return ["-map", "1:s?", "-c:s", "mov_text"]

    incompatible = [s for s in sub_streams if s.get("codecName", "") in _BITMAP_SUBTITLE_CODECS]
    if not incompatible:
        return ["-map", "1:s?", "-c:s", "mov_text"]

    if subtitle_policy == "strict":
        bad_codecs = sorted({s.get("codecName", "unknown") for s in incompatible})
        raise IncompatibleSubtitleError(
            f"Container '{ext}' does not support bitmap subtitle codec(s): {', '.join(bad_codecs)}. "
            "Use '.mkv' or set subtitle_policy='skip_incompatible'."
        )

    compatible = [s for s in sub_streams if s.get("codecName", "") not in _BITMAP_SUBTITLE_CODECS]
    if not compatible:
        return []
    args: List[str] = []
    for s in compatible:
        args.extend(["-map", f"1:s:{int(s['subIndex'])}"])
    args.extend(["-c:s", "mov_text"])
    return args


def _build_decoder_cmd(
    ffmpeg_str: str,
    input_str: str,
    info: VideoInfo,
    pipe_pix_fmt: str,
    hdr_mode: str,
    *,
    extra_input_args: Optional[Sequence[str]] = None,
    segmented: bool = False,
    fps_frac: Optional[Fraction] = None,
    start_time_frac: Optional[Fraction] = None,
    resume_frame: int = 0,
) -> List[str]:
    cmd: List[str] = [ffmpeg_str, "-hide_banner", "-v", "error"]
    if segmented:
        assert fps_frac is not None and start_time_frac is not None
        k_anchor = max(0, int(resume_frame) - 4) if resume_frame > 0 else 0
        skip_frames = int(resume_frame) - k_anchor
        anchor_t = start_time_frac + Fraction(k_anchor * fps_frac.denominator, fps_frac.numerator)
        if resume_frame > 0:
            seek_sec = max(0.0, float(anchor_t) - 10.0)
            cmd.extend(["-ss", f"{seek_sec:.6f}"])
        cmd.append("-copyts")

    if extra_input_args:
        cmd.extend(str(a) for a in extra_input_args)
    cmd.extend(["-i", input_str])

    tonemap_chain = (
        f"zscale=t=linear:npl=100,format=gbrpf32le,zscale=p=bt709,"
        f"tonemap=tonemap=hable:desat=0,zscale=t=bt709:m=bt709:r=tv,format={pipe_pix_fmt}"
    )

    if segmented:
        assert fps_frac is not None and start_time_frac is not None
        k_anchor = max(0, int(resume_frame) - 4) if resume_frame > 0 else 0
        skip_frames = int(resume_frame) - k_anchor
        anchor_t = start_time_frac + Fraction(k_anchor * fps_frac.denominator, fps_frac.numerator)
        vf_parts: List[str] = [
            f"fps={fps_frac.numerator}/{fps_frac.denominator}:start_time={anchor_t.numerator}/{anchor_t.denominator}"
        ]
        if skip_frames > 0:
            vf_parts.append(f"trim=start_frame={skip_frames}")
        vf_parts.append("setpts=PTS-STARTPTS")
        if hdr_mode == "sdr" and info["isHdr"]:
            vf_parts.append(tonemap_chain)
        cmd.extend([
            "-vf", ",".join(vf_parts),
            "-vsync", "0",
            "-f", "rawvideo",
            "-pix_fmt", pipe_pix_fmt,
            "pipe:1",
        ])
    else:
        if hdr_mode == "sdr" and info["isHdr"]:
            cmd.extend(["-vf", tonemap_chain])
        cmd.extend([
            "-r", info["fpsStr"],
            "-f", "rawvideo",
            "-pix_fmt", pipe_pix_fmt,
            "pipe:1",
        ])
    return cmd


def _build_video_encoder_cmd(
    ffmpeg_str: str,
    output_str: str,
    info: VideoInfo,
    *,
    pipe_pix_fmt: str,
    out_w: int,
    out_h: int,
    fps_str: str,
    out_vcodec: str,
    out_pix_fmt: str,
    crf: Any,
    preset: Any,
    hdr_mode: str,
    input_str_for_mux: Optional[str] = None,
    copy_audio: bool = False,
    audio_codec: str = "copy",
    copy_subtitles: bool = False,
    subtitle_policy: str = "strict",
    closed_gop_frames: Optional[int] = None,
    output_format: Optional[str] = None,
    extra_output_args: Optional[Sequence[str]] = None,
) -> List[str]:
    cmd: List[str] = [
        ffmpeg_str, "-hide_banner", "-v", "error", "-y",
        "-f", "rawvideo",
        "-pix_fmt", pipe_pix_fmt,
        "-s", f"{out_w}x{out_h}",
        "-r", fps_str,
        "-i", "pipe:0",
    ]
    if input_str_for_mux is not None:
        cmd.extend(["-i", input_str_for_mux, "-map", "0:v:0"])
        if copy_audio and info["hasAudio"]:
            ext = Path(output_str).suffix.lower()
            acodec = "copy" if ext not in _MP4_LIKE_EXTENSIONS else audio_codec
            cmd.extend(["-map", "1:a?", "-c:a", acodec])
        cmd.extend(_resolve_subtitle_args(output_str, info, copy_subtitles, subtitle_policy))
    else:
        cmd.extend(["-map", "0:v:0", "-an", "-sn"])

    cmd.extend(["-c:v", out_vcodec, "-pix_fmt", out_pix_fmt])
    _append_encoder_quality_and_gop(cmd, out_vcodec, crf, preset, closed_gop_frames=closed_gop_frames)
    _append_color_tags(cmd, info, hdr_mode)

    if extra_output_args:
        cmd.extend(str(a) for a in extra_output_args)
    if output_format:
        cmd.extend(["-f", output_format])
    cmd.append(output_str)
    return cmd


def _build_mux_cmd(
    ffmpeg_str: str,
    concat_file: str,
    input_str: str,
    output_str: str,
    info: VideoInfo,
    *,
    copy_audio: bool,
    audio_codec: str,
    copy_subtitles: bool,
    subtitle_policy: str,
    audio_offset_s: float = 0.0,
) -> List[str]:
    ext = Path(output_str).suffix.lower()
    if audio_codec not in ("copy", "aac"):
        raise ValueError(f"Unsupported audio_codec: {audio_codec!r}; expected 'copy' or 'aac'")

    cmd: List[str] = [
        ffmpeg_str, "-hide_banner", "-v", "error", "-y",
        "-f", "concat", "-safe", "0", "-i", concat_file,
    ]
    if abs(audio_offset_s) > 1e-4:
        cmd.extend(["-itsoffset", f"{audio_offset_s:.6f}"])
    cmd.extend([
        "-i", input_str,
        "-map", "0:v:0",
    ])
    if copy_audio and info["hasAudio"]:
        acodec = "copy" if ext not in _MP4_LIKE_EXTENSIONS else audio_codec
        cmd.extend(["-map", "1:a?", "-c:a", acodec])
    cmd.extend(_resolve_subtitle_args(output_str, info, copy_subtitles, subtitle_policy))
    cmd.extend([
        "-map_metadata", "1",
        "-map_chapters", "1",
        "-c:v", "copy",
        "-metadata:s:v:0", "rotate=0",
        output_str,
    ])
    return cmd


def _compute_source_fingerprint(input_path: Path) -> Dict[str, Any]:
    st = input_path.stat()
    hasher = hashlib.sha256()
    with input_path.open("rb") as fh:
        hasher.update(fh.read(1024 * 1024))
    return {
        "size": int(st.st_size),
        "mtime_ns": int(st.st_mtime_ns),
        "head_sha256_1mb": hasher.hexdigest(),
    }


def _compute_params_hash(payload: Dict[str, Any]) -> str:
    canonical = json.dumps(payload, sort_keys=True, separators=(",", ":"), ensure_ascii=True)
    return hashlib.sha256(canonical.encode("utf-8")).hexdigest()


def _atomic_write_json(path: Path, data: Dict[str, Any]) -> None:
    tmp_path = path.with_name(f".{path.name}.tmp")
    raw = json.dumps(data, indent=2, sort_keys=True, ensure_ascii=False).encode("utf-8")
    with tmp_path.open("wb") as fh:
        fh.write(raw)
        fh.flush()
        try:
            os.fsync(fh.fileno())
        except OSError:
            pass
    os.replace(tmp_path, path)


def _normalize_target_fps(info: VideoInfo) -> Fraction:
    try:
        frac = Fraction(info["fpsStr"])
    except (ValueError, ZeroDivisionError):
        frac = Fraction(30, 1)
    if frac <= 0:
        return Fraction(30, 1)
    fps_val = float(frac)
    if info["isVfr"] and (fps_val < 1.0 or fps_val > 240.0):
        return Fraction(60, 1) if fps_val > 45.0 else Fraction(30, 1)
    return frac.limit_denominator(100000)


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
    crf: Any = _UNSET,
    preset: Any = _UNSET,
    pix_fmt: Optional[str] = None,
    copy_audio: bool = True,
    audio_codec: str = "copy",
    copy_subtitles: bool = True,
    subtitle_policy: str = "strict",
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
    """
    if sr_module is None:
        from . import sr_vulkan as sr_module

    if model_index is None:
        model_index = getattr(sr_module, "MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X")

    norm_hdr_mode = _normalize_hdr_mode(hdr_mode)
    if audio_codec not in ("copy", "aac"):
        raise ValueError(f"Unsupported audio_codec: {audio_codec!r}; expected 'copy' or 'aac'")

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
            segmentIndex=0,
            totalSegments=0,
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
            paused=False,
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
            paused=False,
        )

    info = probe_video(ffmpeg_str, input_str, ffprobe_path=ffprobe_path)
    total_frames = info["totalFrames"]
    in_w = info["width"]
    in_h = info["height"]
    if in_w <= 0 or in_h <= 0:
        raise RuntimeError(f"Invalid probed video dimensions: {in_w}x{in_h}")

    if norm_hdr_mode == "sdr" and info["isHdr"]:
        _check_zscale_filter(ffmpeg_str)

    if width > 0 and height > 0:
        out_w, out_h = int(width), int(height)
    else:
        effective_scale = float(scale) if scale and scale > 0 else _resolve_model_native_scale(sr_module, int(model_index))
        out_w = int(math.ceil(in_w * effective_scale))
        out_h = int(math.ceil(in_h * effective_scale))

    if bit_depth == "auto":
        proc_bit_depth = 16 if (info["bitDepth"] > 8 and norm_hdr_mode != "sdr") else 8
    elif bit_depth in (8, 16, "8", "16"):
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

    dec_cmd = _build_decoder_cmd(
        ffmpeg_str,
        input_str,
        info,
        pipe_pix_fmt,
        norm_hdr_mode,
        extra_input_args=extra_input_args,
        segmented=False,
    )
    enc_cmd = _build_video_encoder_cmd(
        ffmpeg_str,
        output_str,
        info,
        pipe_pix_fmt=pipe_pix_fmt,
        out_w=out_w,
        out_h=out_h,
        fps_str=info["fpsStr"],
        out_vcodec=out_vcodec,
        out_pix_fmt=out_pix_fmt,
        crf=crf,
        preset=preset,
        hdr_mode=norm_hdr_mode,
        input_str_for_mux=input_str,
        copy_audio=copy_audio,
        audio_codec=audio_codec,
        copy_subtitles=copy_subtitles,
        subtitle_policy=subtitle_policy,
        extra_output_args=extra_output_args,
    )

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
                paused=False,
            )

    popen_kw = _subprocess_kwargs(long_running=True)
    dec_stderr: Deque[str] = deque(maxlen=200)
    enc_stderr: Deque[str] = deque(maxlen=200)
    dec_proc = subprocess.Popen(
        dec_cmd,
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        bufsize=in_frame_bytes,
        **popen_kw,
    )
    enc_proc = None
    dec_err_thread = threading.Thread(target=_drain_stderr, args=(dec_proc.stderr, dec_stderr), daemon=True)
    enc_err_thread = None
    dec_err_thread.start()

    total_read_ms = 0.0
    total_proc_ms = 0.0
    total_write_ms = 0.0

    try:
        enc_proc = subprocess.Popen(
            enc_cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            bufsize=out_w * out_h * 3 * bytes_per_sample,
            **popen_kw,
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

            t_r0 = time.monotonic()
            raw_in = _read_exact(dec_proc.stdout, in_frame_bytes)
            total_read_ms += (time.monotonic() - t_r0) * 1000.0
            if not raw_in or len(raw_in) < in_frame_bytes:
                break

            t_p0 = time.monotonic()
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
            total_proc_ms += (time.monotonic() - t_p0) * 1000.0
            if not res or not res.get("data"):
                err_msg = (res.get("error") if isinstance(res, dict) else "") or sr_module.getLastError()
                raise RuntimeError(f"processRaw failed at frame {frames_done}: {err_msg}")

            proc_tick += float(res.get("procTick", 0.0))
            t_w0 = time.monotonic()
            try:
                enc_proc.stdin.write(res["data"])
            except BrokenPipeError as exc:
                raise RuntimeError("FFmpeg encoder pipe closed unexpectedly") from exc
            total_write_ms += (time.monotonic() - t_w0) * 1000.0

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
        _stop_processes((dec_proc, enc_proc), timeout=5.0)
        dec_err_thread.join(timeout=1.0)
        if enc_err_thread is not None:
            enc_err_thread.join(timeout=1.0)
        raise
    finally:
        if cancelled:
            _stop_processes((dec_proc, enc_proc), timeout=5.0)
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
    logger.debug(
        "upscale_video finished: frames=%d read_ms=%.1f proc_ms=%.1f write_ms=%.1f",
        frames_done, total_read_ms, total_proc_ms, total_write_ms,
    )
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
        paused=False,
    )


def upscale_video_segmented(
    ffmpeg_path: Union[str, Path],
    input_path: Union[str, Path],
    output_path: Union[str, Path],
    work_dir: Union[str, Path],
    model_index: Optional[int] = None,
    *,
    encode: VideoEncodeConfig = VideoEncodeConfig(),
    segment: SegmentConfig = SegmentConfig(),
    ffprobe_path: Optional[Union[str, Path]] = None,
    progress_callback: Optional[Callable[[int, int, float], Optional[bool]]] = None,
    status_callback: Optional[Callable[[VideoProgress], Optional[bool]]] = None,
    on_segment_committed: Optional[Callable[[VideoSegmentInfo], None]] = None,
    controller: Optional[VideoTaskController] = None,
    callback_interval: float = 0.15,
    sr_module: Any = None,
) -> VideoUpscaleResult:
    """Stateless segmented video super-resolution with exact rational resume and single final mux."""
    if sr_module is None:
        from . import sr_vulkan as sr_module

    if model_index is None:
        model_index = getattr(sr_module, "MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X")

    norm_hdr_mode = _normalize_hdr_mode(encode.hdr_mode)
    if encode.audio_codec not in ("copy", "aac"):
        raise ValueError(f"Unsupported audio_codec: {encode.audio_codec!r}; expected 'copy' or 'aac'")

    ffmpeg_str = str(ffmpeg_path)
    input_p = Path(input_path)
    input_str = str(input_p)
    output_p = Path(output_path)
    output_str = str(output_p)
    work_p = Path(work_dir)
    min_cb_interval = max(0.0, float(callback_interval))

    frames_done = 0
    proc_tick = 0.0
    total_frames = 0
    current_seg_index = 0
    total_segments_est = 0
    recent_samples: Deque[Tuple[float, int]] = deque(maxlen=30)
    start_time = time.monotonic()
    last_cb_time = -1e9

    def _build_progress(stage: str, paused: bool = False) -> VideoProgress:
        active_elapsed = max(time.monotonic() - start_time, 0.0)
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
            pausedTime=0.0,
            eta=eta_val,
            paused=paused,
            procTick=proc_tick,
            segmentIndex=current_seg_index,
            totalSegments=total_segments_est,
        )

    def _emit_status(stage: str, paused: bool = False) -> bool:
        if status_callback is None:
            return True
        return status_callback(_build_progress(stage, paused=paused)) is not False

    if controller is not None and controller.is_cancelled:
        _emit_status("cancelled")
        return VideoUpscaleResult(
            outputPath=output_str, frames=0, totalFrames=0, inWidth=0, inHeight=0,
            outWidth=0, outHeight=0, inBitDepth=0, procBitDepth=0, outPixFmt="",
            vcodec="", fps=0.0, tick=0.0, pausedTime=0.0, procTick=0.0, avgFps=0.0,
            cancelled=True, paused=False,
        )

    if not _emit_status("probing"):
        _emit_status("cancelled")
        return VideoUpscaleResult(
            outputPath=output_str, frames=0, totalFrames=0, inWidth=0, inHeight=0,
            outWidth=0, outHeight=0, inBitDepth=0, procBitDepth=0, outPixFmt="",
            vcodec="", fps=0.0, tick=0.0, pausedTime=0.0, procTick=0.0, avgFps=0.0,
            cancelled=True, paused=False,
        )

    probe_bin = _resolve_ffprobe(ffmpeg_str, ffprobe_path)
    info = probe_video(ffmpeg_str, input_str, ffprobe_path=ffprobe_path, require_ffprobe=True)
    if not probe_bin:
        probe_bin = _resolve_ffprobe(ffmpeg_str, ffprobe_path) or "ffprobe"

    if info["isVfr"] and not segment.allow_vfr_to_cfr:
        raise VfrConfirmationRequiredError(
            "Variable frame rate (VFR) video detected. Confirm CFR conversion with allow_vfr_to_cfr=True."
        )

    # Validate container subtitle compatibility up-front before spending GPU time
    _resolve_subtitle_args(output_str, info, encode.copy_subtitles, encode.subtitle_policy)

    if norm_hdr_mode == "sdr" and info["isHdr"]:
        _check_zscale_filter(ffmpeg_str)

    in_w = info["width"]
    in_h = info["height"]
    if in_w <= 0 or in_h <= 0:
        raise RuntimeError(f"Invalid probed video dimensions: {in_w}x{in_h}")

    if encode.width > 0 and encode.height > 0:
        out_w, out_h = int(encode.width), int(encode.height)
    else:
        effective_scale = (
            float(encode.scale)
            if encode.scale and encode.scale > 0
            else _resolve_model_native_scale(sr_module, int(model_index))
        )
        out_w = int(math.ceil(in_w * effective_scale))
        out_h = int(math.ceil(in_h * effective_scale))

    if encode.bit_depth == "auto":
        proc_bit_depth = 16 if (info["bitDepth"] > 8 and norm_hdr_mode != "sdr") else 8
    elif encode.bit_depth in (8, 16, "8", "16"):
        proc_bit_depth = int(encode.bit_depth)
    else:
        raise ValueError(f"bit_depth must be 'auto', 8, or 16; got {encode.bit_depth!r}")

    out_vcodec = encode.vcodec or ("libx265" if proc_bit_depth == 16 else "libx264")
    out_pix_fmt = encode.pix_fmt or _default_out_pix_fmt(out_vcodec, proc_bit_depth)
    if encode.even_dimensions and any(tag in out_pix_fmt.lower() for tag in ("420", "nv12", "p010", "p012", "p016")):
        out_w = _ensure_even(out_w)
        out_h = _ensure_even(out_h)

    pipe_pix_fmt = "rgb48le" if proc_bit_depth == 16 else "rgb24"
    bytes_per_sample = 2 if proc_bit_depth == 16 else 1
    in_frame_bytes = in_w * in_h * 3 * bytes_per_sample

    fps_frac = _normalize_target_fps(info)
    start_time_frac = Fraction(info["startTimeStr"])
    target_fps = float(fps_frac)
    target_fps_str = f"{fps_frac.numerator}/{fps_frac.denominator}"
    total_frames = info["totalFrames"]
    if total_frames <= 0 and info["duration"] > 0:
        total_frames = int(round(info["duration"] * target_fps))

    seg_frames_k = min(
        max(1, int(round(float(segment.segment_seconds) * target_fps))),
        max(1, int(segment.max_segment_frames)),
    )
    total_segments_est = max(1, int(math.ceil(total_frames / float(seg_frames_k)))) if total_frames > 0 else 0

    work_p.mkdir(parents=True, exist_ok=True)
    # Remove orphaned temp artifacts from prior crashes
    for leftover in work_p.glob("*.tmp*"):
        try:
            if leftover.is_file():
                leftover.unlink()
        except OSError:
            pass

    source_fp = _compute_source_fingerprint(input_p)
    model_id_str = (
        segment.model_identity
        if segment.model_identity is not None
        else f"index:{int(model_index)}"
    )
    crf_norm = None if encode.crf is _UNSET else encode.crf
    preset_norm = None if encode.preset is _UNSET else encode.preset
    params_hash = _compute_params_hash({
        "model_identity": model_id_str,
        "out_w": out_w,
        "out_h": out_h,
        "fps_num": fps_frac.numerator,
        "fps_den": fps_frac.denominator,
        "bit_depth": proc_bit_depth,
        "vcodec": out_vcodec,
        "crf": crf_norm,
        "preset": preset_norm,
        "pix_fmt": out_pix_fmt,
        "hdr_mode": norm_hdr_mode,
        "extra_output_args": list(encode.extra_output_args) if encode.extra_output_args else [],
    })

    manifest_path = work_p / "manifest.json"
    done_segments: List[Dict[str, Any]] = []
    if segment.resume and manifest_path.is_file():
        try:
            manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
        except Exception as exc:
            raise ManifestMismatchError(f"Corrupted manifest.json: {exc}") from exc
        if manifest.get("manifest_version") != 1:
            raise ManifestMismatchError(f"Unsupported manifest_version: {manifest.get('manifest_version')!r}")
        if manifest.get("source_fingerprint") != source_fp:
            raise ManifestMismatchError("Source video file changed since previous run (fingerprint mismatch)")
        if manifest.get("params_hash") != params_hash:
            raise ManifestMismatchError("Encoding or model parameters changed since previous run (params_hash mismatch)")

        fps_frac = Fraction(int(manifest["fps_num"]), int(manifest["fps_den"]))
        start_time_frac = Fraction(str(manifest["start_time"]))
        target_fps = float(fps_frac)
        target_fps_str = f"{fps_frac.numerator}/{fps_frac.denominator}"
        seg_frames_k = int(manifest["segment_frames_k"])
        for seg_entry in manifest.get("segments") or []:
            if seg_entry.get("status") != "done":
                continue
            seg_file = work_p / str(seg_entry["file"])
            if not seg_file.is_file():
                raise ManifestMismatchError(f"Missing committed segment file: {seg_file}")
            done_segments.append(dict(seg_entry))
        done_segments.sort(key=lambda s: int(s["index"]))
    else:
        # Fresh run: clean old segments
        for old_seg in work_p.glob("seg_*.mkv"):
            try:
                old_seg.unlink()
            except OSError:
                pass
        manifest = {
            "manifest_version": 1,
            "source_fingerprint": source_fp,
            "params_hash": params_hash,
            "start_time": f"{start_time_frac.numerator}/{start_time_frac.denominator}",
            "fps_num": fps_frac.numerator,
            "fps_den": fps_frac.denominator,
            "segment_frames_k": seg_frames_k,
            "segments": [],
        }
        _atomic_write_json(manifest_path, manifest)

    resume_frame = sum(int(s["actual_frames"]) for s in done_segments)
    frames_done = resume_frame
    all_segments_finished = bool(done_segments and done_segments[-1].get("is_final") is True)
    next_seg_index = (int(done_segments[-1]["index"]) + 1) if done_segments else 0
    current_seg_index = next_seg_index
    if total_frames > 0:
        total_segments_est = max(len(done_segments) + (0 if all_segments_finished else 1), total_segments_est)

    start_time = time.monotonic()
    cancelled = False
    paused_out = False

    total_read_ms = 0.0
    total_proc_ms = 0.0
    total_write_ms = 0.0
    total_commit_ms = 0.0

    if not all_segments_finished:
        popen_kw = _subprocess_kwargs(long_running=True)
        dec_cmd = _build_decoder_cmd(
            ffmpeg_str,
            input_str,
            info,
            pipe_pix_fmt,
            norm_hdr_mode,
            extra_input_args=encode.extra_input_args,
            segmented=True,
            fps_frac=fps_frac,
            start_time_frac=start_time_frac,
            resume_frame=resume_frame,
        )
        dec_stderr: Deque[str] = deque(maxlen=200)
        dec_proc = subprocess.Popen(
            dec_cmd,
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            bufsize=in_frame_bytes,
            **popen_kw,
        )
        dec_err_thread = threading.Thread(target=_drain_stderr, args=(dec_proc.stderr, dec_stderr), daemon=True)
        dec_err_thread.start()

        enc_proc: Any = None
        enc_stderr: Deque[str] = deque(maxlen=200)
        enc_err_thread: Optional[threading.Thread] = None
        seg_tmp_path: Optional[Path] = None
        seg_final_path: Optional[Path] = None
        seg_start_frame = resume_frame
        seg_frames = 0
        seg_start_wall = time.monotonic()

        def _cleanup_active_encoder(remove_tmp: bool = True) -> None:
            nonlocal enc_proc, enc_err_thread, seg_tmp_path
            if enc_proc is not None:
                _stop_processes((enc_proc,), timeout=3.0)
                for s in (enc_proc.stdin, enc_proc.stderr):
                    if s is not None:
                        try:
                            s.close()
                        except Exception:
                            pass
                enc_proc = None
            if enc_err_thread is not None:
                enc_err_thread.join(timeout=1.0)
                enc_err_thread = None
            if remove_tmp and seg_tmp_path is not None:
                try:
                    if seg_tmp_path.is_file():
                        seg_tmp_path.unlink()
                except OSError:
                    pass
            seg_tmp_path = None

        def _open_segment_encoder(seg_idx: int) -> None:
            nonlocal enc_proc, enc_stderr, enc_err_thread, seg_tmp_path, seg_final_path
            nonlocal seg_start_frame, seg_frames, seg_start_wall, current_seg_index
            current_seg_index = seg_idx
            seg_start_frame = frames_done
            seg_frames = 0
            seg_start_wall = time.monotonic()
            seg_final_path = work_p / f"seg_{seg_idx:04d}.mkv"
            seg_tmp_path = work_p / f"seg_{seg_idx:04d}.tmp.mkv"
            enc_cmd = _build_video_encoder_cmd(
                ffmpeg_str,
                str(seg_tmp_path),
                info,
                pipe_pix_fmt=pipe_pix_fmt,
                out_w=out_w,
                out_h=out_h,
                fps_str=target_fps_str,
                out_vcodec=out_vcodec,
                out_pix_fmt=out_pix_fmt,
                crf=encode.crf,
                preset=encode.preset,
                hdr_mode=norm_hdr_mode,
                input_str_for_mux=None,
                closed_gop_frames=seg_frames_k,
                output_format="matroska",
                extra_output_args=encode.extra_output_args,
            )
            enc_stderr = deque(maxlen=200)
            enc_proc = subprocess.Popen(
                enc_cmd,
                stdin=subprocess.PIPE,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
                bufsize=out_w * out_h * 3 * bytes_per_sample,
                **popen_kw,
            )
            enc_err_thread = threading.Thread(target=_drain_stderr, args=(enc_proc.stderr, enc_stderr), daemon=True)
            enc_err_thread.start()

        def _seal_and_commit_segment(is_final: bool, seal_timeout: Optional[float] = None) -> bool:
            nonlocal enc_proc, enc_err_thread, seg_tmp_path, seg_final_path
            nonlocal next_seg_index, total_commit_ms
            if enc_proc is None or seg_frames <= 0 or seg_tmp_path is None or seg_final_path is None:
                _cleanup_active_encoder(remove_tmp=True)
                return False

            t_c0 = time.monotonic()
            _emit_status("committing_segment")
            try:
                if enc_proc.stdin is not None:
                    enc_proc.stdin.close()
            except Exception:
                pass
            try:
                enc_rc = enc_proc.wait(timeout=seal_timeout)
            except subprocess.TimeoutExpired:
                _cleanup_active_encoder(remove_tmp=True)
                return False
            if enc_err_thread is not None:
                enc_err_thread.join(timeout=2.0)
                enc_err_thread = None
            for s in (enc_proc.stdin, enc_proc.stderr):
                if s is not None:
                    try:
                        s.close()
                    except Exception:
                        pass
            enc_proc = None

            if enc_rc != 0:
                try:
                    if seg_tmp_path.is_file():
                        seg_tmp_path.unlink()
                except OSError:
                    pass
                raise RuntimeError(f"FFmpeg segment encoder failed (exit {enc_rc}): {' | '.join(enc_stderr)}")

            actual_frames = _probe_segment_frame_count(probe_bin, str(seg_tmp_path))
            if actual_frames != seg_frames:
                try:
                    if seg_tmp_path.is_file():
                        seg_tmp_path.unlink()
                except OSError:
                    pass
                raise RuntimeError(
                    f"Segment frame count mismatch for {seg_final_path.name}: "
                    f"expected {seg_frames}, probed {actual_frames}"
                )

            os.replace(seg_tmp_path, seg_final_path)
            seg_bytes = seg_final_path.stat().st_size if seg_final_path.is_file() else 0
            seg_elapsed = max(0.0, time.monotonic() - seg_start_wall)

            seg_record = {
                "index": next_seg_index,
                "start_frame": seg_start_frame,
                "actual_frames": actual_frames,
                "file": seg_final_path.name,
                "bytes": int(seg_bytes),
                "is_final": bool(is_final),
                "status": "done",
            }
            done_segments.append(seg_record)
            manifest["segments"] = list(done_segments)
            _atomic_write_json(manifest_path, manifest)

            seg_info = VideoSegmentInfo(
                index=next_seg_index,
                startFrame=seg_start_frame,
                actualFrames=actual_frames,
                filePath=str(seg_final_path),
                bytes=int(seg_bytes),
                isFinal=bool(is_final),
                elapsed=seg_elapsed,
            )
            next_seg_index += 1
            seg_tmp_path = None
            seg_final_path = None
            total_commit_ms += (time.monotonic() - t_c0) * 1000.0
            if on_segment_committed is not None:
                on_segment_committed(seg_info)
            return True

        try:
            assert dec_proc.stdout is not None
            while True:
                if controller is not None:
                    if controller.is_cancelled:
                        cancelled = True
                        break
                    if controller.is_graceful_stop:
                        if seg_frames >= 1:
                            _seal_and_commit_segment(is_final=False, seal_timeout=5.0)
                        else:
                            _cleanup_active_encoder(remove_tmp=True)
                        paused_out = True
                        break

                t_r0 = time.monotonic()
                raw_in = _read_exact(dec_proc.stdout, in_frame_bytes)
                total_read_ms += (time.monotonic() - t_r0) * 1000.0
                if not raw_in or len(raw_in) < in_frame_bytes:
                    # EOF reached
                    if seg_frames >= 1:
                        _seal_and_commit_segment(is_final=True)
                    elif done_segments and not done_segments[-1].get("is_final"):
                        done_segments[-1]["is_final"] = True
                        manifest["segments"] = list(done_segments)
                        _atomic_write_json(manifest_path, manifest)
                    break

                if enc_proc is None:
                    _open_segment_encoder(next_seg_index)

                t_p0 = time.monotonic()
                res = sr_module.processRaw(
                    raw_in,
                    in_w,
                    in_h,
                    3,
                    int(model_index),
                    outWidth=out_w,
                    outHeight=out_h,
                    bitDepth=proc_bit_depth,
                    tileSize=int(encode.tile_size),
                )
                total_proc_ms += (time.monotonic() - t_p0) * 1000.0
                if not res or not res.get("data"):
                    err_msg = (res.get("error") if isinstance(res, dict) else "") or sr_module.getLastError()
                    raise RuntimeError(f"processRaw failed at frame {frames_done}: {err_msg}")

                proc_tick += float(res.get("procTick", 0.0))
                t_w0 = time.monotonic()
                assert enc_proc is not None and enc_proc.stdin is not None
                try:
                    enc_proc.stdin.write(res["data"])
                except BrokenPipeError as exc:
                    raise RuntimeError("FFmpeg segment encoder pipe closed unexpectedly") from exc
                total_write_ms += (time.monotonic() - t_w0) * 1000.0

                frames_done += 1
                seg_frames += 1
                now = time.monotonic()
                active_elapsed = max(now - start_time, 1e-6)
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
                        if progress_callback(frames_done, total_frames, frames_done / active_elapsed) is False:
                            cancelled = True
                            break
                    if status_callback is not None:
                        if not _emit_status("upscaling", paused=False):
                            cancelled = True
                            break

                # Check graceful stop / segment rotation thresholds
                if controller is not None and controller.is_cancelled:
                    cancelled = True
                    break
                if controller is not None and controller.is_graceful_stop:
                    _seal_and_commit_segment(is_final=False, seal_timeout=5.0)
                    paused_out = True
                    break

                wall_elapsed = time.monotonic() - seg_start_wall
                if seg_frames >= seg_frames_k or (seg_frames >= 1 and wall_elapsed >= float(segment.max_segment_wall_s)):
                    _seal_and_commit_segment(is_final=False)

            if not cancelled and not paused_out:
                dec_rc = dec_proc.wait()
                dec_err_thread.join(timeout=2.0)
                if dec_rc != 0:
                    raise RuntimeError(f"FFmpeg decoder failed (exit {dec_rc}): {' | '.join(dec_stderr)}")
        except Exception:
            _cleanup_active_encoder(remove_tmp=True)
            _stop_processes((dec_proc,), timeout=5.0)
            dec_err_thread.join(timeout=1.0)
            raise
        finally:
            if cancelled or paused_out:
                _cleanup_active_encoder(remove_tmp=True)
                _stop_processes((dec_proc,), timeout=5.0)
                dec_err_thread.join(timeout=1.0)
            for stream in (dec_proc.stdout, dec_proc.stderr):
                if stream is not None:
                    try:
                        stream.close()
                    except Exception:
                        pass

    if cancelled or paused_out:
        total_tick = max(time.monotonic() - start_time, 0.0)
        avg_fps = (frames_done / total_tick) if total_tick > 0 else 0.0
        _emit_status("paused" if paused_out else "cancelled", paused=paused_out)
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
            fps=target_fps,
            tick=total_tick,
            pausedTime=0.0,
            procTick=proc_tick,
            avgFps=avg_fps,
            cancelled=cancelled,
            paused=paused_out,
        )

    if not done_segments:
        raise RuntimeError("No video frames were decoded or committed")

    # Final container-aware single mux
    _emit_status("concatenating")
    concat_path = work_p / "concat.txt"
    concat_lines = ["ffconcat version 1.0"]
    for seg_entry in done_segments:
        rel_name = str(seg_entry["file"]).replace("'", "'\\''")
        dur_frac = Fraction(int(seg_entry["actual_frames"]) * fps_frac.denominator, fps_frac.numerator)
        concat_lines.append(f"file '{rel_name}'")
        concat_lines.append(f"duration {float(dur_frac):.9f}")
    concat_path.write_text("\n".join(concat_lines) + "\n", encoding="utf-8")

    audio_offset_s = 0.0
    if encode.copy_audio and info["hasAudio"]:
        audio_start = _probe_audio_start_time(probe_bin, input_str)
        if audio_start is not None:
            audio_offset_s = float(audio_start - start_time_frac)

    out_parent = output_p.parent
    if out_parent and str(out_parent) not in ("", "."):
        out_parent.mkdir(parents=True, exist_ok=True)

    tmp_output_p = output_p.with_name(f"{output_p.stem}.sr_tmp{output_p.suffix}")
    mux_cmd = _build_mux_cmd(
        ffmpeg_str,
        str(concat_path),
        input_str,
        str(tmp_output_p),
        info,
        copy_audio=encode.copy_audio,
        audio_codec=encode.audio_codec,
        copy_subtitles=encode.copy_subtitles,
        subtitle_policy=encode.subtitle_policy,
        audio_offset_s=audio_offset_s,
    )
    mux_proc = subprocess.run(
        mux_cmd,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        **_subprocess_kwargs(long_running=False),
    )
    if mux_proc.returncode != 0:
        err = mux_proc.stderr.decode("utf-8", errors="replace").strip()
        try:
            if tmp_output_p.is_file():
                tmp_output_p.unlink()
        except OSError:
            pass
        raise RuntimeError(f"FFmpeg final concat/mux failed (exit {mux_proc.returncode}): {err}")

    # Verify final muxed file has a valid video stream before replacing destination
    _probe_segment_frame_count(probe_bin, str(tmp_output_p))
    os.replace(tmp_output_p, output_p)

    # Clean up segmented work directory after atomic replacement
    for seg_entry in done_segments:
        try:
            (work_p / str(seg_entry["file"])).unlink()
        except OSError:
            pass
    for aux in (concat_path, manifest_path):
        try:
            if aux.is_file():
                aux.unlink()
        except OSError:
            pass
    try:
        work_p.rmdir()
    except OSError:
        pass

    total_tick = max(time.monotonic() - start_time, 0.0)
    avg_fps = frames_done / total_tick if total_tick > 0 else 0.0
    logger.debug(
        "upscale_video_segmented finished: frames=%d segments=%d read_ms=%.1f proc_ms=%.1f write_ms=%.1f commit_ms=%.1f",
        frames_done, len(done_segments), total_read_ms, total_proc_ms, total_write_ms, total_commit_ms,
    )
    _emit_status("done")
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
        fps=target_fps,
        tick=total_tick,
        pausedTime=0.0,
        procTick=proc_tick,
        avgFps=avg_fps,
        cancelled=False,
        paused=False,
    )
