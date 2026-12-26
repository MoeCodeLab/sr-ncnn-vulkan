"""Simple FFmpeg-piped video super-resolution powered by ``sr_vulkan.processRaw``."""

from collections import deque
from fractions import Fraction
import json
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import threading
import time
from typing import Any, Callable, Deque, Dict, List, Optional, Sequence, Tuple, Union
import uuid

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
    procTick: float
    avgFps: float
    cancelled: bool


_HIGH_BIT_PIX_FMTS = (
    "10le", "10be", "12le", "12be", "14le", "14be", "16le", "16be",
    "p010", "p012", "p016", "p210", "p212", "p216", "p410", "p412", "p416",
    "rgb48", "bgr48", "rgba64", "bgra64", "gray10", "gray12", "gray14", "gray16",
    "gbrp10", "gbrp12", "gbrp14", "gbrp16", "xyz12",
)
_HDR_TRCS = ("smpte2084", "arib-std-b67")
_HW_10BIT_P010_ENCODERS = ("nvenc", "qsv", "vaapi", "amf", "mf")
_HW_ENCODERS_NO_CRF = ("nvenc", "qsv", "vaapi", "amf", "mf", "videotoolbox", "v4l2m2m", "rkmpp", "omx")
_HW_ENCODERS_NO_PRESET = ("vaapi", "videotoolbox", "amf", "v4l2m2m", "rkmpp", "omx")
_UNKNOWN_COLOR_VALUES = ("", "unknown", "unspecified", "reserved")
_MP4_LIKE_EXTENSIONS = frozenset({".mp4", ".m4v", ".mov"})
_UNSET: Any = object()


def _subprocess_kwargs() -> Dict[str, Any]:
    if os.name == "nt":
        return {"creationflags": getattr(subprocess, "CREATE_NO_WINDOW", 0x08000000)}
    return {}


def _stop_processes(procs: Sequence[Any], timeout: float = 5.0) -> None:
    for proc in procs:
        if proc is not None and proc.poll() is None:
            try:
                proc.terminate()
            except Exception:
                pass
    for proc in procs:
        if proc is not None:
            try:
                proc.wait(timeout=timeout)
            except Exception:
                try:
                    proc.kill()
                    proc.wait(timeout=2.0)
                except Exception:
                    pass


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


def _resolve_ffprobe(ffmpeg_path: str, ffprobe_path: Optional[Union[str, Path]] = None) -> Optional[str]:
    if ffprobe_path:
        return str(ffprobe_path)
    p = Path(ffmpeg_path)
    if p.name:
        probe_name = p.name.replace("ffmpeg", "ffprobe")
        if probe_name != p.name:
            cand = p.with_name(probe_name)
            if cand.is_file():
                return str(cand)
    return shutil.which("ffprobe")


def _extract_rotation(video_stream: Dict[str, Any]) -> int:
    tags = video_stream.get("tags") or {}
    if "rotate" in tags:
        try:
            return int(float(tags["rotate"]))
        except (TypeError, ValueError):
            pass
    for item in video_stream.get("side_data_list") or []:
        if isinstance(item, dict) and "rotation" in item:
            try:
                return int(float(item["rotation"]))
            except (TypeError, ValueError):
                pass
    return 0


def _probe_with_ffmpeg_fallback(ffmpeg_path: str, input_path: str) -> VideoInfo:
    proc = subprocess.run(
        [ffmpeg_path, "-hide_banner", "-i", input_path],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        **_subprocess_kwargs(),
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
    width, height = int(size_match.group(1)), int(size_match.group(2))

    fps, fps_str = 30.0, "30/1"
    fps_match = re.search(r",\s*(\d+(?:\.\d+)?)\s*(?:fps|tbr)\b", video_line)
    if fps_match:
        parsed_fps, parsed_str = _parse_fps(fps_match.group(1))
        if parsed_fps > 0:
            fps, fps_str = parsed_fps, parsed_str

    pix_match = re.search(r"Video:\s*[^,]+,\s*([a-zA-Z0-9_]+)", video_line)
    pix_fmt = pix_match.group(1) if pix_match else "yuv420p"
    bit_depth = _infer_bit_depth(pix_fmt)

    duration = 0.0
    dur_match = re.search(r"Duration:\s*(\d+):(\d+):(\d+(?:\.\d+)?)", text)
    if dur_match:
        duration = int(dur_match.group(1)) * 3600 + int(dur_match.group(2)) * 60 + float(dur_match.group(3))
    total_frames = int(round(duration * fps)) if duration > 0 else 0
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
        [probe_bin, "-v", "error", "-show_streams", "-show_format", "-of", "json", input_str],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        **_subprocess_kwargs(),
    )
    if proc.returncode != 0:
        err = proc.stderr.decode("utf-8", errors="replace").strip()
        raise RuntimeError(f"ffprobe failed (exit {proc.returncode}): {err}")

    payload = json.loads(proc.stdout.decode("utf-8", errors="replace"))
    streams = payload.get("streams") or []
    fmt_info = payload.get("format") or {}

    video_stream = None
    fallback_video_stream = None
    has_audio = False
    has_subtitles = False
    for stream in streams:
        ctype = stream.get("codec_type")
        if ctype == "video":
            disposition = stream.get("disposition") or {}
            is_attached_pic = int(disposition.get("attached_pic") or 0) == 1
            if fallback_video_stream is None:
                fallback_video_stream = stream
            if not is_attached_pic and video_stream is None:
                video_stream = stream
        elif ctype == "audio":
            has_audio = True
        elif ctype == "subtitle":
            has_subtitles = True

    if video_stream is None:
        video_stream = fallback_video_stream
    if video_stream is None:
        raise RuntimeError(f"No video stream found in: {input_str}")

    width = int(video_stream["width"])
    height = int(video_stream["height"])
    rotation = _extract_rotation(video_stream)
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

    info_dict = VideoInfo(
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
        isHdr=color_trc.lower() in _HDR_TRCS,
        hasAudio=has_audio,
        hasSubtitles=has_subtitles,
        rotation=rotation,
    )
    if video_stream.get("index") is not None:
        try:
            info_dict["videoStreamIndex"] = int(video_stream["index"])  # type: ignore[typeddict-unknown-key]
        except (TypeError, ValueError):
            pass
    return info_dict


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
    crf: Optional[int] = _UNSET,  # type: ignore[assignment]
    preset: Optional[str] = _UNSET,  # type: ignore[assignment]
    pix_fmt: Optional[str] = None,
    copy_audio: bool = True,
    copy_subtitles: bool = True,
    even_dimensions: bool = True,
    ffprobe_path: Optional[Union[str, Path]] = None,
    extra_input_args: Optional[Sequence[str]] = None,
    extra_output_args: Optional[Sequence[str]] = None,
    progress_callback: Optional[Callable[[int, int, float], Optional[bool]]] = None,
    sr_module: Any = None,
) -> VideoUpscaleResult:
    """Synchronously upscale a video file by streaming raw RGB frames through FFmpeg pipes.

    Requires ``sr_vulkan.init()`` and ``sr_vulkan.initSet()`` to have been called before
    invoking this function.
    """
    if sr_module is None:
        from . import _require_native_module
        sr_module = _require_native_module()

    if model_index is None:
        model_index = getattr(sr_module, "MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X")

    ffmpeg_str = str(ffmpeg_path)
    input_str = str(input_path)
    out_path = Path(output_path)
    output_str = str(out_path)

    info = probe_video(ffmpeg_str, input_str, ffprobe_path=ffprobe_path)
    in_w, in_h = info["width"], info["height"]
    total_frames = info["totalFrames"]
    if in_w <= 0 or in_h <= 0:
        raise RuntimeError(f"Invalid probed video dimensions: {in_w}x{in_h}")

    if width < 0 or height < 0 or (width > 0) != (height > 0):
        raise ValueError("width and height must both be > 0 when specified")

    if width > 0 and height > 0:
        out_w, out_h = int(width), int(height)
    else:
        effective_scale = float(scale) if scale and scale > 0 else _resolve_model_native_scale(sr_module, int(model_index))
        out_w = int(math.ceil(in_w * effective_scale))
        out_h = int(math.ceil(in_h * effective_scale))

    if bit_depth == "auto":
        proc_bit_depth = 16 if info["bitDepth"] > 8 else 8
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
    out_frame_bytes = out_w * out_h * 3 * bytes_per_sample

    dec_cmd: List[str] = [ffmpeg_str, "-hide_banner", "-v", "error"]
    if extra_input_args:
        dec_cmd.extend(str(a) for a in extra_input_args)
    video_stream_index = info.get("videoStreamIndex")
    map_spec = f"0:{video_stream_index}" if video_stream_index is not None else "0:v:0"
    dec_cmd.extend([
        "-i", input_str,
        "-map", map_spec,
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
        sub_codec = "mov_text" if Path(output_str).suffix.lower() in _MP4_LIKE_EXTENSIONS else "copy"
        enc_cmd.extend(["-map", "1:s?", "-c:s", sub_codec])

    out_vcodec_l = out_vcodec.lower()
    is_hw_no_crf = any(hw in out_vcodec_l for hw in _HW_ENCODERS_NO_CRF)
    is_hw_no_preset = any(hw in out_vcodec_l for hw in _HW_ENCODERS_NO_PRESET)
    effective_preset = (None if is_hw_no_preset else "medium") if preset is _UNSET else preset
    effective_crf = (None if is_hw_no_crf else 18) if crf is _UNSET else crf

    enc_cmd.extend(["-c:v", out_vcodec, "-pix_fmt", out_pix_fmt])
    if effective_preset:
        enc_cmd.extend(["-preset", str(effective_preset)])
    if effective_crf is not None:
        enc_cmd.extend(["-crf", str(effective_crf)])

    for flag, val in (
        ("-color_primaries", info["colorPrimaries"]),
        ("-color_trc", info["colorTrc"]),
        ("-colorspace", info["colorSpace"]),
        ("-color_range", info["colorRange"]),
    ):
        if val.lower() not in _UNKNOWN_COLOR_VALUES:
            enc_cmd.extend([flag, val])

    out_parent = out_path.parent
    if out_parent and str(out_parent) not in ("", "."):
        out_parent.mkdir(parents=True, exist_ok=True)
    tmp_dir = out_parent if (out_parent and str(out_parent) not in ("", ".")) else Path(".")
    tmp_out_path = tmp_dir / f".{out_path.stem}.{uuid.uuid4().hex[:8]}.tmp{out_path.suffix}"

    if extra_output_args:
        enc_cmd.extend(str(a) for a in extra_output_args)
    enc_cmd.append(str(tmp_out_path))

    popen_kw = _subprocess_kwargs()
    dec_stderr: Deque[str] = deque(maxlen=100)
    enc_stderr: Deque[str] = deque(maxlen=100)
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

    frames_done = 0
    proc_tick = 0.0
    cancelled = False
    start_time = time.monotonic()

    try:
        enc_proc = subprocess.Popen(
            enc_cmd,
            stdin=subprocess.PIPE,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            bufsize=out_frame_bytes,
            **popen_kw,
        )
        enc_err_thread = threading.Thread(target=_drain_stderr, args=(enc_proc.stderr, enc_stderr), daemon=True)
        enc_err_thread.start()

        assert dec_proc.stdout is not None and enc_proc.stdin is not None
        while True:
            raw_in = _read_exact(dec_proc.stdout, in_frame_bytes)
            if len(raw_in) == 0:
                break
            if len(raw_in) < in_frame_bytes:
                raise RuntimeError(
                    f"FFmpeg decoder produced truncated frame at frame {frames_done}: "
                    f"expected {in_frame_bytes} bytes, got {len(raw_in)} bytes"
                )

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
            if progress_callback is not None:
                elapsed = max(time.monotonic() - start_time, 1e-6)
                if progress_callback(frames_done, total_frames, frames_done / elapsed) is False:
                    cancelled = True
                    break

        if not cancelled:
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
            if tmp_out_path.exists():
                os.replace(str(tmp_out_path), str(out_path))
    except Exception:
        _stop_processes((dec_proc, enc_proc), timeout=5.0)
        dec_err_thread.join(timeout=1.0)
        if enc_err_thread is not None:
            enc_err_thread.join(timeout=1.0)
        try:
            if tmp_out_path.exists():
                tmp_out_path.unlink()
        except OSError:
            pass
        raise
    finally:
        if cancelled:
            _stop_processes((dec_proc, enc_proc), timeout=5.0)
            try:
                if tmp_out_path.exists():
                    tmp_out_path.unlink()
            except OSError:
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

    tick = max(time.monotonic() - start_time, 0.0)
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
        tick=tick,
        procTick=proc_tick,
        avgFps=(frames_done / tick) if tick > 1e-6 else 0.0,
        cancelled=cancelled,
    )
