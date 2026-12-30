#############################################################################
##
## BSD 3-Clause License
##
## Copyright (c) 2021-2026, tonquer, mengnitj
## All rights reserved.
##
## Redistribution and use in source and binary forms, with or without
## modification, are permitted provided that the following conditions are met:
##
## 1. Redistributions of source code must retain the above copyright notice,
##    this list of conditions and the following disclaimer.
##
## 2. Redistributions in binary form must reproduce the above copyright notice,
##    this list of conditions and the following disclaimer in the documentation
##    and/or other materials provided with the distribution.
##
## 3. Neither the name of the copyright holder nor the names of its
##    contributors may be used to endorse or promote products derived from
##    this software without specific prior written permission.
##
## THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS"
## AND ANY EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE
## IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE
## ARE DISCLAIMED. IN NO EVENT SHALL THE COPYRIGHT HOLDER OR CONTRIBUTORS BE
## LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL, SPECIAL, EXEMPLARY, OR
## CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT OF
## SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
## INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN
## CONTRACT, STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE)
## ARISING IN ANY WAY OUT OF THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE
## POSSIBILITY OF SUCH DAMAGE.
##
#############################################################################
"""Type stubs and API documentation for the ``sr_vulkan.sr_vulkan`` native module."""

import sys
from typing import Iterable, List, Optional, Tuple, Union, overload

if sys.version_info >= (3, 8):
    from typing import Literal, TypedDict
else:
    from typing_extensions import Literal, TypedDict

# ---------------------------------------------------------------------------
# Built-in model index constants (standard mode: odd indices, starting from 1)
# ---------------------------------------------------------------------------

# Waifu2x CUnet
MODEL_WAIFU2X_CUNET_UP1X_DENOISE0X: int = ...
MODEL_WAIFU2X_CUNET_UP1X_DENOISE1X: int = ...
MODEL_WAIFU2X_CUNET_UP1X_DENOISE2X: int = ...
MODEL_WAIFU2X_CUNET_UP1X_DENOISE3X: int = ...
MODEL_WAIFU2X_CUNET_UP2X: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE0X: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE1X: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE2X: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X: int = ...

# Waifu2x UpConv-7 Anime
MODEL_WAIFU2X_ANIME_UP2X: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE0X: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE1X: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE2X: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE3X: int = ...

# Waifu2x UpConv-7 Photo
MODEL_WAIFU2X_PHOTO_UP2X: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE0X: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE1X: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE2X: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE3X: int = ...

# Real-CUGAN Pro
MODEL_REALCUGAN_PRO_UP2X: int = ...
MODEL_REALCUGAN_PRO_UP2X_CONSERVATIVE: int = ...
MODEL_REALCUGAN_PRO_UP2X_DENOISE3X: int = ...
MODEL_REALCUGAN_PRO_UP3X: int = ...
MODEL_REALCUGAN_PRO_UP3X_CONSERVATIVE: int = ...
MODEL_REALCUGAN_PRO_UP3X_DENOISE3X: int = ...

# Real-CUGAN SE
MODEL_REALCUGAN_SE_UP2X: int = ...
MODEL_REALCUGAN_SE_UP2X_CONSERVATIVE: int = ...
MODEL_REALCUGAN_SE_UP2X_DENOISE1X: int = ...
MODEL_REALCUGAN_SE_UP2X_DENOISE2X: int = ...
MODEL_REALCUGAN_SE_UP2X_DENOISE3X: int = ...
MODEL_REALCUGAN_SE_UP3X: int = ...
MODEL_REALCUGAN_SE_UP3X_CONSERVATIVE: int = ...
MODEL_REALCUGAN_SE_UP3X_DENOISE3X: int = ...
MODEL_REALCUGAN_SE_UP4X: int = ...
MODEL_REALCUGAN_SE_UP4X_CONSERVATIVE: int = ...
MODEL_REALCUGAN_SE_UP4X_DENOISE3X: int = ...

# Real-CUGAN NOSE
MODEL_REALCUGAN_NOSE_UP2X_DENOISE: int = ...

# RealSR
MODEL_REALSR_DF2K_UP4X: int = ...

# Real-ESRGAN
MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X: int = ...
MODEL_REALESRGAN_ANIMAVIDEOV3_UP3X: int = ...
MODEL_REALESRGAN_ANIMAVIDEOV3_UP4X: int = ...
MODEL_REALESRGAN_X4PLUS_UP4X: int = ...
MODEL_REALESRGAN_X4PLUSANIME_UP4X: int = ...

# APISR
MODEL_APISR_RRDB_UP2X: int = ...
MODEL_APISR_RRDB_UP4X: int = ...

# ClearReality
MODEL_CLEAR_REALITY_V1_SOFT_UP4X: int = ...
MODEL_CLEAR_REALITY_V1_UP4X: int = ...

# Ani4K
MODEL_ANI4KV2_G6I2_COMPACT_UP2X: int = ...
MODEL_ANI4KV2_G6I2_ULTRACOMPACT_UP2X: int = ...

# Nomos
MODEL_NOMOS8K_SPAN_OTF_WEAK_UP4X: int = ...
MODEL_NOMOS8K_SPAN_OTF_MEDIUM_UP4X: int = ...
MODEL_NOMOS8K_SPAN_OTF_STRONG_UP4X: int = ...
MODEL_NOMOS8K_SC_UP4X: int = ...
MODEL_NOMOS_WEBPHOTO_ESRGAN_UP4X: int = ...

# JaNai
MODEL_ANIMEJANAI_HD_V3_COMPACT_UP2X: int = ...
MODEL_ANIMEJANAI_HD_V3_ULTRACOMPACT_UP2X: int = ...
MODEL_ANIMEJANAI_HD_V3_SUPERULTRACOMPACT_UP2X: int = ...
MODEL_ANIMEJANAI_HD_V3SHARP1_COMPACT_UP2X: int = ...
MODEL_ANIMEJANAI_HD_V3SHARP1_ULTRACOMPACT_UP2X: int = ...
MODEL_ANIMEJANAI_HD_V3SHARP1_SUPERULTRACOMPACT_UP2X: int = ...
MODEL_ANIMEJANAI_SD_V1BETA34_COMPACT_UP2X: int = ...
MODEL_ILLUSTRATIONJANAI_V1_ESRGAN_UP2X: int = ...
MODEL_ILLUSTRATIONJANAI_V1_ESRGAN_UP4X: int = ...
MODEL_ILLUSTRATIONJANAI_V3DENOISE_SPAN_S_UP2X: int = ...
MODEL_ILLUSTRATIONJANAI_V3DETAIL_SPAN_S_UP2X: int = ...
MODEL_MANGAJANAI_1200P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_1300P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_1400P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_1500P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_1600P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_1920P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_2048P_V1_ESRGAN_UP2X: int = ...
MODEL_MANGAJANAI_1200P_V1_ESRGAN_UP4X: int = ...
MODEL_MANGAJANAI_1300P_V1_ESRGAN_UP4X: int = ...
MODEL_MANGAJANAI_1400P_V1_ESRGAN_UP4X: int = ...
MODEL_MANGAJANAI_1500P_V1_ESRGAN_UP4X: int = ...
MODEL_MANGAJANAI_1600P_V1_ESRGAN_UP4X: int = ...
MODEL_MANGAJANAI_1920P_V1_ESRGAN_UP4X: int = ...
MODEL_MANGAJANAI_2048P_V1_ESRGAN_UP4X: int = ...

# OpenModelDB
MODEL_MODERN_SPANIMATION_V2_UP2X: int = ...
MODEL_ANIMESHARP_UP4X: int = ...
MODEL_MANGA109_ATTEMPT_UP4X: int = ...
MODEL_ULTRASHARP_UP4X: int = ...
MODEL_REMACRI_UP4X: int = ...
MODEL_NMKD_SIAX_UP4X: int = ...
MODEL_NMKD_SUPERSCALE_SP_UP4X: int = ...
MODEL_ANIMESHARP_V4_RCAN_UP2X: int = ...
MODEL_ULTRASHARP_V2_LITE_UP4X: int = ...
MODEL_NOMOS2_REALPLKSR_DYSAMPLE_UP4X: int = ...

# Auto routers
MODEL_MANGAJANAI_AUTO_UP2X: int = ...
MODEL_MANGAJANAI_AUTO_UP4X: int = ...
MODEL_JANAI_AUTO_ESRGAN_UP2X: int = ...
MODEL_JANAI_AUTO_ESRGAN_UP4X: int = ...

# ---------------------------------------------------------------------------
# Built-in model index constants (TTA mode: even indices, higher quality / slower)
# ---------------------------------------------------------------------------

# Waifu2x CUnet (TTA)
MODEL_WAIFU2X_CUNET_UP1X_DENOISE0X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP1X_DENOISE1X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP1X_DENOISE2X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP1X_DENOISE3X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP2X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE0X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE1X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE2X_TTA: int = ...
MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X_TTA: int = ...

# Waifu2x UpConv-7 Anime (TTA)
MODEL_WAIFU2X_ANIME_UP2X_TTA: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE0X_TTA: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE1X_TTA: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE2X_TTA: int = ...
MODEL_WAIFU2X_ANIME_UP2X_DENOISE3X_TTA: int = ...

# Waifu2x UpConv-7 Photo (TTA)
MODEL_WAIFU2X_PHOTO_UP2X_TTA: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE0X_TTA: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE1X_TTA: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE2X_TTA: int = ...
MODEL_WAIFU2X_PHOTO_UP2X_DENOISE3X_TTA: int = ...

# Real-CUGAN Pro (TTA)
MODEL_REALCUGAN_PRO_UP2X_TTA: int = ...
MODEL_REALCUGAN_PRO_UP2X_CONSERVATIVE_TTA: int = ...
MODEL_REALCUGAN_PRO_UP2X_DENOISE3X_TTA: int = ...
MODEL_REALCUGAN_PRO_UP3X_TTA: int = ...
MODEL_REALCUGAN_PRO_UP3X_CONSERVATIVE_TTA: int = ...
MODEL_REALCUGAN_PRO_UP3X_DENOISE3X_TTA: int = ...

# Real-CUGAN SE (TTA)
MODEL_REALCUGAN_SE_UP2X_TTA: int = ...
MODEL_REALCUGAN_SE_UP2X_CONSERVATIVE_TTA: int = ...
MODEL_REALCUGAN_SE_UP2X_DENOISE1X_TTA: int = ...
MODEL_REALCUGAN_SE_UP2X_DENOISE2X_TTA: int = ...
MODEL_REALCUGAN_SE_UP2X_DENOISE3X_TTA: int = ...
MODEL_REALCUGAN_SE_UP3X_TTA: int = ...
MODEL_REALCUGAN_SE_UP3X_CONSERVATIVE_TTA: int = ...
MODEL_REALCUGAN_SE_UP3X_DENOISE3X_TTA: int = ...
MODEL_REALCUGAN_SE_UP4X_TTA: int = ...
MODEL_REALCUGAN_SE_UP4X_CONSERVATIVE_TTA: int = ...
MODEL_REALCUGAN_SE_UP4X_DENOISE3X_TTA: int = ...

# Real-CUGAN NOSE (TTA)
MODEL_REALCUGAN_NOSE_UP2X_DENOISE_TTA: int = ...

# RealSR (TTA)
MODEL_REALSR_DF2K_UP4X_TTA: int = ...

# Real-ESRGAN (TTA)
MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X_TTA: int = ...
MODEL_REALESRGAN_ANIMAVIDEOV3_UP3X_TTA: int = ...
MODEL_REALESRGAN_ANIMAVIDEOV3_UP4X_TTA: int = ...
MODEL_REALESRGAN_X4PLUS_UP4X_TTA: int = ...
MODEL_REALESRGAN_X4PLUSANIME_UP4X_TTA: int = ...

# APISR (TTA)
MODEL_APISR_RRDB_UP2X_TTA: int = ...
MODEL_APISR_RRDB_UP4X_TTA: int = ...

# ClearReality (TTA)
MODEL_CLEAR_REALITY_V1_SOFT_UP4X_TTA: int = ...
MODEL_CLEAR_REALITY_V1_UP4X_TTA: int = ...

# Ani4K (TTA)
MODEL_ANI4KV2_G6I2_COMPACT_UP2X_TTA: int = ...
MODEL_ANI4KV2_G6I2_ULTRACOMPACT_UP2X_TTA: int = ...

# Nomos (TTA)
MODEL_NOMOS8K_SPAN_OTF_WEAK_UP4X_TTA: int = ...
MODEL_NOMOS8K_SPAN_OTF_MEDIUM_UP4X_TTA: int = ...
MODEL_NOMOS8K_SPAN_OTF_STRONG_UP4X_TTA: int = ...
MODEL_NOMOS8K_SC_UP4X_TTA: int = ...
MODEL_NOMOS_WEBPHOTO_ESRGAN_UP4X_TTA: int = ...

# JaNai (TTA)
MODEL_ANIMEJANAI_HD_V3_COMPACT_UP2X_TTA: int = ...
MODEL_ANIMEJANAI_HD_V3_ULTRACOMPACT_UP2X_TTA: int = ...
MODEL_ANIMEJANAI_HD_V3_SUPERULTRACOMPACT_UP2X_TTA: int = ...
MODEL_ANIMEJANAI_HD_V3SHARP1_COMPACT_UP2X_TTA: int = ...
MODEL_ANIMEJANAI_HD_V3SHARP1_ULTRACOMPACT_UP2X_TTA: int = ...
MODEL_ANIMEJANAI_HD_V3SHARP1_SUPERULTRACOMPACT_UP2X_TTA: int = ...
MODEL_ANIMEJANAI_SD_V1BETA34_COMPACT_UP2X_TTA: int = ...
MODEL_ILLUSTRATIONJANAI_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_ILLUSTRATIONJANAI_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_ILLUSTRATIONJANAI_V3DENOISE_SPAN_S_UP2X_TTA: int = ...
MODEL_ILLUSTRATIONJANAI_V3DETAIL_SPAN_S_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1200P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1300P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1400P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1500P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1600P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1920P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_2048P_V1_ESRGAN_UP2X_TTA: int = ...
MODEL_MANGAJANAI_1200P_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_MANGAJANAI_1300P_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_MANGAJANAI_1400P_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_MANGAJANAI_1500P_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_MANGAJANAI_1600P_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_MANGAJANAI_1920P_V1_ESRGAN_UP4X_TTA: int = ...
MODEL_MANGAJANAI_2048P_V1_ESRGAN_UP4X_TTA: int = ...

# OpenModelDB (TTA)
MODEL_MODERN_SPANIMATION_V2_UP2X_TTA: int = ...
MODEL_ANIMESHARP_UP4X_TTA: int = ...
MODEL_MANGA109_ATTEMPT_UP4X_TTA: int = ...
MODEL_ULTRASHARP_UP4X_TTA: int = ...
MODEL_REMACRI_UP4X_TTA: int = ...
MODEL_NMKD_SIAX_UP4X_TTA: int = ...
MODEL_NMKD_SUPERSCALE_SP_UP4X_TTA: int = ...
MODEL_ANIMESHARP_V4_RCAN_UP2X_TTA: int = ...
MODEL_ULTRASHARP_V2_LITE_UP4X_TTA: int = ...
MODEL_NOMOS2_REALPLKSR_DYSAMPLE_UP4X_TTA: int = ...

# Auto routers (TTA)
MODEL_MANGAJANAI_AUTO_UP2X_TTA: int = ...
MODEL_MANGAJANAI_AUTO_UP4X_TTA: int = ...
MODEL_JANAI_AUTO_ESRGAN_UP2X_TTA: int = ...
MODEL_JANAI_AUTO_ESRGAN_UP4X_TTA: int = ...

# Type aliases
_FORMAT = Literal[
    "",
    "jpg",
    "jpeg",
    "png",
    "bmp",
    "webp",
    "apng",
    "jxl",
    "avif",
    "gif",
    "tiff",
    "tif",
    "jp2",
    "j2k",
    "ico",
    "tga",
]
_ENGINE = Literal["realesrgan", "waifu2x", "realcugan", "realsr"]
_ERROR_CODE = Literal["ok", "oom", "device_lost", "model_error", "io_error", "invalid_arg", "unsupported", "internal_error"]
_PIXEL_FORMAT = Literal["auto", "rgb", "rgba", "bgra", "auto_bgra", "auto_qt"]
# Deprecated: used only by the deprecated ``load()`` tuple interface.
_LOAD_RESULT = Tuple[Optional[bytes], str, int, float]

HAS_SYNC_STOP: bool
HAS_AVIF_ENCODE: bool

class ModelInfo(TypedDict):
    """Model metadata dictionary returned by ``getModelList()``."""
    index: int
    ttaIndex: int
    name: str
    modelDir: str
    fileName: str
    engine: _ENGINE
    scale: int
    noise: int
    prepadding: int
    isBuiltin: bool
    isAutoRoute: bool
    routeTargets: List[str]

class QueueLimits(TypedDict):
    """Async queue backpressure configuration and live backlog returned by ``getQueueLimits()``."""
    maxTasks: int
    maxBytes: int
    inflightTasks: int
    inflightBytes: int

class LoadResult(TypedDict):
    """Result dictionary returned by ``load2()``, ``process()``, and ``convert()``."""
    data: Optional[bytes]
    format: str
    inFormat: str
    inWidth: int
    inHeight: int
    outWidth: int
    outHeight: int
    bitDepth: int
    modelIndex: int
    requestedModelIndex: int
    isAnimated: bool
    backId: int
    tick: float
    decodeTick: float
    procTick: float
    encodeTick: float
    error: str
    errorCode: _ERROR_CODE

class RawProcessResult(LoadResult):
    """Result dictionary returned by ``processRaw()``."""
    channels: int

class DecodeRawResult(TypedDict):
    """Result dictionary returned by ``decodeRaw()``."""
    data: Optional[bytes]
    width: int
    height: int
    channels: int
    pixelFormat: str
    origWidth: int
    origHeight: int
    bitDepth: int
    outBitDepth: int
    hasAlpha: bool
    format: str
    isAnimated: bool
    error: str
    errorCode: _ERROR_CODE

class ProbeResult(TypedDict):
    """Result dictionary returned by ``probe()``."""
    format: str
    width: int
    height: int
    origWidth: int
    origHeight: int
    isAnimated: bool
    frameCount: int
    hasAlpha: bool
    bitDepth: int
    loopCount: int
    orientation: int
    error: str
    errorCode: _ERROR_CODE

class AnimFrameResult(TypedDict):
    """Frame dictionary returned by ``AnimDecoder.nextFrame()``."""
    data: Optional[bytes]
    width: int
    height: int
    channels: int
    pixelFormat: str
    durationMs: int
    frameIndex: int
    error: str
    errorCode: _ERROR_CODE

class AnimDecoder:
    """Streaming frame-by-frame animated image decoder (GIF/WebP/APNG/JXL/AVIF & static images).

    Does not require ``init()`` or ``initSet()``; releases the GIL during decoding and
    maintains an internal instance mutex for safe cross-thread usage.
    """

    def __init__(
        self,
        data: Union[bytes, bytearray, memoryview],
        maxEdge: int = 0,
        maxWidth: int = 0,
        maxHeight: int = 0,
        autoTransform: Optional[bool] = None,
        pixelFormat: _PIXEL_FORMAT = "bgra",
    ) -> None: ...

    @property
    def isValid(self) -> bool: ...
    @property
    def format(self) -> str: ...
    @property
    def width(self) -> int: ...
    @property
    def height(self) -> int: ...
    @property
    def origWidth(self) -> int: ...
    @property
    def origHeight(self) -> int: ...
    @property
    def isAnimated(self) -> bool: ...
    @property
    def frameCount(self) -> int: ...
    @property
    def loopCount(self) -> int: ...
    @property
    def error(self) -> str: ...
    @property
    def errorCode(self) -> str: ...

    def nextFrame(self) -> Optional[AnimFrameResult]: ...
    def setTargetSize(self, maxWidth: int = 0, maxHeight: int = 0, maxEdge: int = 0) -> bool: ...
    def reset(self) -> bool: ...
    def close(self) -> None: ...
    def __enter__(self) -> "AnimDecoder": ...
    def __exit__(self, exc_type: object, exc_val: object, exc_tb: object) -> None: ...


# ---------------------------------------------------------------------------
# Initialization & device queries
# ---------------------------------------------------------------------------

def init() -> int:
    """Initialize ncnn and the Vulkan GPU instance.

    Must be called before ``getGpuInfo()``, ``getGpuCoreNum()``, ``getCpuCoreNum()``,
    ``setThreadNum()``, and ``initSet()``.

    Returns:
        0 on success (or if already initialized), or < 0 on Vulkan/GPU init failure
        (CPU mode can still be used via ``initSet(gpuId=-1)``).
    """

def getGpuInfo() -> Optional[List[str]]:
    """Get the list of available Vulkan GPU device names.

    Returns:
        List of GPU device name strings (empty list if no Vulkan GPU is available),
        or None if ``init()`` has not been called.
    """

def getGpuCoreNum(gpuId: int = 0) -> int:
    """Get the Vulkan compute queue count for a GPU.

    Args:
        gpuId: GPU index from ``getGpuInfo()`` (default 0).

    Returns:
        Compute queue count, or 0 if not initialized or ``gpuId`` is out of range.
    """

def getCpuCoreNum() -> int:
    """Get the number of CPU cores reported by ncnn.

    Returns:
        CPU core count, or 0 if ``init()`` has not been called.
    """

def setThreadNum(decodeNum: int, procNum: int, encodeNum: int) -> int:
    """Set worker thread counts for decode, proc, and encode stages.

    Must be called after ``init()`` and before ``initSet()``.
    Pass ``(0, 0, 0)`` to enable sync-only mode without background queue threads
    (``process()`` and ``processRaw()`` work normally, while async ``add()``,
    ``load()``, and ``load2()`` fail immediately with ``"async queue threads disabled"``).

    Args:
        decodeNum: Number of image decode threads (0..128; 0 uses default 1 unless all three are 0).
        procNum: Number of super-resolution inference threads (0..128; 0 uses default 1 unless all three are 0).
        encodeNum: Number of image encode threads (0..128; 0 uses default 1 unless all three are 0).

    Returns:
        0 on success; -1 if not initialized, ``initSet()`` already called, or values
        out of range; -2 on invalid arguments.
    """

def initSet(gpuId: int, cpuNum: int = 0, noDefaultPath: int = 0) -> int:
    """Configure the compute device and start worker threads.

    Must be called after ``init()``.

    Args:
        gpuId: GPU index from ``getGpuInfo()``, or -1 for CPU mode
            (automatically falls back to -1 if no Vulkan GPU is available).
        cpuNum: CPU thread count in CPU mode (0..128; 0 uses ``max(1, cpu_count // 2)``).
        noDefaultPath: If 0 (default) and ``setModelPath()`` was not called, uses the
            ``sr_vulkan`` package directory as the default model search path (for
            pip-installed ``sr-vulkan-model-*`` packages). Set non-zero to skip.

    Returns:
        0 on success (or if already initialized), or -1 on error (check ``getLastError()``).
    """

def stop(wait: bool = False) -> int:
    """Clear all queues, stop worker threads, release ncnn/Vulkan resources, and reset state.

    Args:
        wait: If True, synchronously wait for all in-flight synchronous calls, worker
            threads, and Vulkan/GPU teardown to finish before returning (default False).

    Returns:
        0.
    """


# ---------------------------------------------------------------------------
# Configuration & models
# ---------------------------------------------------------------------------

def setDebug(isDebug: Union[bool, int], /) -> int:
    """Enable or disable debug logging to stdout/stderr (positional argument only).

    Args:
        isDebug: True/1 to enable debug logs, False/0 to disable (default False).

    Returns:
        0 on success, or -1 on invalid argument.
    """

def setWebpQuality(quality: int, /) -> int:
    """Set WebP output encoding quality (positional argument only).

    Args:
        quality: Quality from 1 to 99 (lossy WebP) or 100 (lossless WebP, default 80).

    Returns:
        0 on success, or -1 if ``quality`` is outside 1..100.
    """

def setAvifQuality(quality: int, /) -> int:
    """Set AVIF output encoding quality (positional argument only).

    Args:
        quality: Quality from 1 to 99 (lossy AVIF) or 100 (lossless AVIF, default 75).

    Returns:
        0 on success, or -1 if ``quality`` is outside 1..100.
    """

def setAvifSpeed(speed: int, /) -> int:
    """Set AVIF output encoding speed preset (positional argument only).

    Args:
        speed: Speed preset from 0 (slowest, best compression) to 10 (fastest, default 6).

    Returns:
        0 on success, or -1 if ``speed`` is outside 0..10.
    """

def setJpegQuality(quality: int, /) -> int:
    """Set JPEG output encoding quality (positional argument only).

    Args:
        quality: Quality from 1 to 100 (default 85).

    Returns:
        0 on success, or -1 if ``quality`` is outside 1..100.
    """

def setJxlQuality(quality: int, /) -> int:
    """Set JPEG XL output encoding quality (positional argument only).

    Args:
        quality: Quality from 1 to 99 (lossy via Butteraugli distance; 90 = distance 1.0,
            default 90) or 100 (mathematically lossless).

    Returns:
        0 on success, or -1 if ``quality`` is outside 1..100.
    """

def setGifQuality(quality: int, /) -> int:
    """Set GIF output quantization quality (positional argument only).

    Args:
        quality: Quality from 1 to 100 (default 90).

    Returns:
        0 on success, or -1 if ``quality`` is outside 1..100.
    """

def setAutoTransform(flag: bool, /) -> int:
    """Enable or disable automatic EXIF orientation transform on decode (positional argument only).

    Args:
        flag: True to auto-orient images according to EXIF metadata (default True),
            False to disable.

    Returns:
        0 on success, or -1 on invalid argument.
    """

def setRealcuganSyncgap(syncgap: int, /) -> int:
    """Set Real-CUGAN tile syncgap mode (positional argument only).

    Args:
        syncgap: 1 (slow, highest quality, default), 2 (medium), or 3 (fast).

    Returns:
        0 on success, or -1 if ``syncgap`` is outside 1..3.
    """

def setModelCacheSize(size: int) -> int:
    """Set the maximum number of loaded models retained in the shared LRU cache.

    If ``size`` is smaller than the current cached count, least-recently-used
    models are evicted immediately.

    Args:
        size: Maximum cached model count (>= 0; default 6; 0 disables model
            caching and clears existing entries).

    Returns:
        0 on success, or -1 if ``size`` is negative or invalid.
    """

def getModelCacheSize() -> int:
    """Get the current maximum number of loaded models retained in the shared LRU cache.

    Returns:
        Current LRU cache capacity (default 6; 0 means caching is disabled).
    """

def setQueueLimits(maxTasks: int = 0, maxBytes: int = 0) -> int:
    """Configure backpressure limits for in-flight tasks in the async ``add()``/``load2()`` pipeline.

    When a configured limit is reached, ``add()`` rejects immediately (non-blocking) with ``-4``
    and ``getLastError() == "async queue limit exceeded"`` so single-threaded producer/consumer
    loops cannot deadlock.

    Args:
        maxTasks: Maximum number of in-flight tasks across all async queues (0 = unlimited, default 0).
        maxBytes: Admission/payload soft budget in bytes (0 = unlimited, default 0). Checked against
            compressed input size on ``add()`` and updated to encoded output size after encoding
            (decoded/intermediate buffers and VRAM are not counted; an already-admitted task whose
            encoded output exceeds ``maxBytes`` still completes while blocking new submissions until
            drained). Pair with ``maxTasks`` for tighter overall memory bounds.

    Returns:
        0 on success, or -1 if either argument is negative or invalid.
    """

def getQueueLimits() -> QueueLimits:
    """Get current async queue backpressure limits and live in-flight backlog counters.

    Returns:
        ``QueueLimits`` dict with keys ``maxTasks``, ``maxBytes``, ``inflightTasks``, and ``inflightBytes``.
    """

def setModelPath(path: Optional[str] = None, /) -> int:
    """Set the custom root directory for model files (positional argument only).

    Args:
        path: Directory containing model subdirectories (``waifu2x``, ``realcugan``,
            ``realesrgan``, ``realsr``, or custom ``modelDir``). If omitted or None,
            uses the ``sr_vulkan`` package directory.

    Returns:
        0 on success, or -1 on invalid argument or path resolution failure.
    """

def getModelName(modelIndex: int, /) -> Optional[str]:
    """Get the model name for a built-in or registered custom model index (positional argument only).

    Args:
        modelIndex: Model index (accepts both normal and TTA indices).

    Returns:
        Model name string on success (with ``_TTA`` suffix for TTA indices),
        or None if ``modelIndex`` is invalid (check ``getLastError()``).
    """

def getModelList() -> List[ModelInfo]:
    """Return metadata dicts for all registered models (built-in and custom).

    Returns:
        List of ``ModelInfo`` dicts with keys ``index``, ``ttaIndex``, ``name``,
        ``modelDir``, ``fileName``, ``engine``, ``scale``, ``noise``,
        ``prepadding``, ``isBuiltin``, ``isAutoRoute``, and ``routeTargets``.
    """

def registerModel(
    modelName: str,
    modelDir: str,
    scale: int,
    prepadding: int = -1,
    engine: Optional[_ENGINE] = "realesrgan",
    noise: int = -1,
    fileName: Optional[str] = "",
) -> int:
    """Register a super-resolution ncnn model (``<fileName>.param`` and ``<fileName>.bin``).

    Re-registering the same ``(modelName, modelDir)`` updates metadata if changed
    and returns the existing ``modelIndex``.

    Args:
        modelName: Logical model name for registration and ``getModelName()``.
        modelDir: Directory containing the model files (absolute path, subdirectory
            relative to the path set by ``setModelPath()``/default path, or ``""`` for
            the base model directory).
        scale: Native upscale ratio (1, 2, 3, or 4).
        prepadding: Border prepadding in pixels (-1 = engine default, >= 0 = explicit).
        engine: SuperResolution engine (``"realesrgan"``, ``"waifu2x"``,
            ``"realcugan"``, or ``"realsr"``; default ``"realesrgan"``, case-insensitive).
        noise: Optional denoise level (default -1; used by ``waifu2x``/``realcugan``).
        fileName: Model filename without ``.param``/``.bin`` extension (default ``""``
            or None uses ``modelName``).

    Returns:
        Registered ``modelIndex`` (odd int >= 1; TTA mode index is ``modelIndex + 1``),
        or -1 on error (check ``getLastError()``).
    """


def unregisterModel(modelIndex: int) -> int:
    """Unregister a previously registered custom model and evict it from the shared cache.

    Built-in models cannot be unregistered.

    Args:
        modelIndex: Model index returned by ``registerModel()`` (normal or TTA index).

    Returns:
        0 on success, or -1 if invalid or built-in (check ``getLastError()``).
    """


# ---------------------------------------------------------------------------
# Task submission, conversion & queue management
# ---------------------------------------------------------------------------

@overload
def add(
    data: Union[bytes, bytearray, memoryview],
    modelIndex: int,
    backId: int,
    scale: float,
    format: _FORMAT = "",
    tileSize: int = 0,
    quality: Optional[int] = None,
) -> int:
    """Enqueue an asynchronous super-resolution task scaled by a target ratio.

    Args:
        data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp,
            apng, jxl, avif).
        modelIndex: Built-in ``MODEL_*`` constant, custom index from ``registerModel()``
            (``modelIndex + 1`` for TTA), or < 0 to skip SR inference and only resize/convert.
        backId: User-defined integer callback ID returned with the result in ``load2()``.
        scale: Target upscale factor (> 0).
        format: Export format (``""`` keeps input format).
            Supported: ``""``, ``"jpg"``, ``"jpeg"``, ``"png"``, ``"bmp"``, ``"webp"``,
            ``"apng"``, ``"jxl"``, ``"gif"``, and ``"avif"`` (when ``HAS_AVIF_ENCODE`` is True).
        tileSize: Tile size in pixels (0 = auto-select by model and GPU heap budget;
            lower values reduce VRAM/RAM usage).
        quality: Optional per-call output quality (``1..100`` for ``jpg``/``webp``/``avif``/``jxl``/``gif``;
            ``100`` enables lossless mode for ``webp``/``avif``/``jxl``). ``None`` uses global/default settings.

    Returns:
        Positive task ID (> 0) on success; -1 if not initialized, sync-only mode, or invalid
        scale/format/quality; -2 on invalid parameters; -3 on invalid data/OOM;
        -4 if async queue limits configured via ``setQueueLimits()`` are exceeded.
    """

@overload
def add(
    data: Union[bytes, bytearray, memoryview],
    modelIndex: int,
    backId: int,
    width: int,
    height: int,
    format: _FORMAT = "",
    tileSize: int = 0,
    quality: Optional[int] = None,
) -> int:
    """Enqueue an asynchronous super-resolution task resized to exact output dimensions.

    Args:
        data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp,
            apng, jxl, avif).
        modelIndex: Built-in ``MODEL_*`` constant, custom index from ``registerModel()``
            (``modelIndex + 1`` for TTA), or < 0 to skip SR inference and only resize/convert.
        backId: User-defined integer callback ID returned with the result in ``load2()``.
        width: Target output width in pixels (> 0).
        height: Target output height in pixels (> 0).
        format: Export format (``""`` keeps input format).
            Supported: ``""``, ``"jpg"``, ``"jpeg"``, ``"png"``, ``"bmp"``, ``"webp"``,
            ``"apng"``, ``"jxl"``, ``"gif"``, and ``"avif"`` (when ``HAS_AVIF_ENCODE`` is True).
        tileSize: Tile size in pixels (0 = auto-select by model and GPU heap budget;
            lower values reduce VRAM/RAM usage).
        quality: Optional per-call output quality (``1..100`` for ``jpg``/``webp``/``avif``/``jxl``/``gif``;
            ``100`` enables lossless mode for ``webp``/``avif``/``jxl``). ``None`` uses global/default settings.

    Returns:
        Positive task ID (> 0) on success; -1 if not initialized, sync-only mode, or invalid
        scale/format/quality; -2 on invalid parameters; -3 on invalid data/OOM;
        -4 if async queue limits configured via ``setQueueLimits()`` are exceeded.
    """

@overload
def process(
    data: Union[bytes, bytearray, memoryview],
    modelIndex: int,
    scale: float,
    format: _FORMAT = "",
    tileSize: int = 0,
    quality: Optional[int] = None,
) -> Optional[LoadResult]:
    """Synchronously run super-resolution scaled by a target ratio.

    Executes decode -> inference -> encode on the calling thread (with GIL released)
    and returns a ``LoadResult`` dict identical to ``load2()``.

    Args:
        data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp,
            apng, jxl, avif; preserves 16-bit for png/apng/jxl).
        modelIndex: Built-in ``MODEL_*`` constant, custom index from ``registerModel()``
            (``modelIndex + 1`` for TTA), or < 0 to skip SR inference and only resize/convert.
        scale: Target upscale factor (> 0).
        format: Export format (``""`` keeps input format).
        tileSize: Tile size in pixels (0 = auto-select).
        quality: Optional per-call output quality (``1..100`` for ``jpg``/``webp``/``avif``/``jxl``/``gif``;
            ``100`` enables lossless mode for ``webp``/``avif``/``jxl``). ``None`` uses global/default settings.

    Returns:
        ``LoadResult`` dict (``data`` is None and ``error`` is non-empty on task error),
        or None if not initialized or arguments are invalid (check ``getLastError()``).
    """

@overload
def process(
    data: Union[bytes, bytearray, memoryview],
    modelIndex: int,
    width: int,
    height: int,
    format: _FORMAT = "",
    tileSize: int = 0,
    quality: Optional[int] = None,
) -> Optional[LoadResult]:
    """Synchronously run super-resolution resized to exact output dimensions.

    Args:
        data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp,
            apng, jxl, avif; preserves 16-bit for png/apng/jxl).
        modelIndex: Built-in ``MODEL_*`` constant, custom index from ``registerModel()``
            (``modelIndex + 1`` for TTA), or < 0 to skip SR inference and only resize/convert.
        width: Target output width in pixels (> 0).
        height: Target output height in pixels (> 0).
        format: Export format (``""`` keeps input format).
        tileSize: Tile size in pixels (0 = auto-select).
        quality: Optional per-call output quality (``1..100`` for ``jpg``/``webp``/``avif``/``jxl``/``gif``;
            ``100`` enables lossless mode for ``webp``/``avif``/``jxl``). ``None`` uses global/default settings.

    Returns:
        ``LoadResult`` dict (``data`` is None and ``error`` is non-empty on task error),
        or None if not initialized or arguments are invalid (check ``getLastError()``).
    """

def processRaw(
    data: Union[bytes, bytearray, memoryview],
    width: int,
    height: int,
    channels: int,
    modelIndex: int,
    scale: float = 0.0,
    outWidth: int = 0,
    outHeight: int = 0,
    bitDepth: int = 8,
    tileSize: int = 0,
) -> Optional[RawProcessResult]:
    """Synchronously run super-resolution on raw interleaved RGB/RGBA pixel bytes.

    Skips image decoding and encoding completely (ideal for FFmpeg video pipes and
    in-memory buffers). Supports both 8-bit (``uint8``) and 16-bit (native-endian
    ``uint16``) interleaved RGB/RGBA data.

    Args:
        data: Raw pixel buffer of length ``width * height * channels * (bitDepth // 8)``.
        width: Input frame width in pixels (> 0).
        height: Input frame height in pixels (> 0).
        channels: Number of channels (3 for RGB, 4 for RGBA).
        modelIndex: Built-in ``MODEL_*`` constant, custom index from ``registerModel()``
            (``modelIndex + 1`` for TTA), or < 0 to resize without SR inference.
        scale: Target upscale ratio (> 0; ignored when both ``outWidth > 0`` and ``outHeight > 0``).
        outWidth: Optional exact output width in pixels (> 0).
        outHeight: Optional exact output height in pixels (> 0).
        bitDepth: Per-channel bit depth (8 or 16; default 8).
        tileSize: Tile size in pixels (0 = auto-select).

    Returns:
        ``RawProcessResult`` dict where ``"data"`` holds raw interleaved RGB/RGBA bytes,
        or None if not initialized or arguments are invalid (check ``getLastError()``).
    """

def load(block: int = 0) -> Optional[_LOAD_RESULT]:
    """[DEPRECATED] Retrieve a completed task from the output queue as a 4-tuple.

    .. deprecated:: 3.0.0
        Use ``load2()`` instead, which returns an extensible ``LoadResult`` dict
        containing image dimensions, bit depth, stage timings, and per-task errors.

    Args:
        block: 0 to block until a result is available or ``stop()`` is called (default 0);
            non-zero (e.g. 1) for non-blocking mode.

    Returns:
        Tuple ``(data, format, backId, tick)`` where ``data`` is output image bytes
        (None if the task failed — check ``getLastError()``), ``format`` is the
        output format string, ``backId`` is the callback ID passed to ``add()``, and
        ``tick`` is total processing time in seconds; or None if not initialized, stopped,
        or no result is ready in non-blocking mode.
    """

def load2(block: int = 0) -> Optional[LoadResult]:
    """Retrieve a completed task from the output queue as an extensible dict.

    Behaves like ``load()``, returning a dictionary instead of a tuple so additional
    fields can be added without breaking callers.

    Args:
        block: 0 to block until a result is available or ``stop()`` is called (default 0);
            non-zero (e.g. 1) for non-blocking mode.

    Returns:
        Dictionary containing:
            - ``"data"`` (``bytes | None``): Output image bytes, or None on task error.
            - ``"format"`` (``str``): Output format string (empty string on task error).
            - ``"inFormat"`` (``str``): Detected input format string (empty string if decode failed).
            - ``"inWidth"`` (``int``): Input image width in pixels (0 if decode failed).
            - ``"inHeight"`` (``int``): Input image height in pixels (0 if decode failed).
            - ``"outWidth"`` (``int``): Output image width in pixels (0 on task error).
            - ``"outHeight"`` (``int``): Output image height in pixels (0 on task error).
            - ``"bitDepth"`` (``int``): Encoded output bit depth per channel (``8``, ``12``
              for 12-bit AVIF, or ``16`` for PNG/APNG/JXL/TIFF/JP2/J2K; ``0`` on task error).
              For ``processRaw()``, reflects raw buffer bit depth (``8`` or ``16``).
            - ``"modelIndex"`` (``int``): Actual model index executed (for auto-route presets,
              the resolved concrete target model index; otherwise the submitted index).
            - ``"requestedModelIndex"`` (``int``): Original model index submitted to ``add()`` /
              ``process()`` (unchanged even when auto-routed).
            - ``"isAnimated"`` (``bool``): True if input image has multiple frames (animated), else False.
            - ``"backId"`` (``int``): Callback ID passed to ``add()``.
            - ``"tick"`` (``float``): Total processing time in seconds.
            - ``"decodeTick"`` (``float``): Decode stage time in seconds.
            - ``"procTick"`` (``float``): Inference stage time in seconds.
            - ``"encodeTick"`` (``float``): Encode stage time in seconds.
            - ``"error"`` (``str``): Per-task error message (empty string on success).
            - ``"errorCode"`` (``str``): Machine-readable error code (``"ok"``, ``"oom"``,
              ``"device_lost"``, ``"model_error"``, ``"io_error"``, ``"invalid_arg"``,
              ``"unsupported"``, ``"internal_error"``).

        Returns None if not initialized, in sync-only mode, stopped, or no result is ready in non-blocking mode.
    """

def convert(
    data: Union[bytes, bytearray, memoryview],
    format: _FORMAT = "",
    width: int = 0,
    height: int = 0,
    autoTransform: Optional[bool] = None,
    quality: Optional[int] = None,
) -> Optional[LoadResult]:
    """Synchronously convert image format and/or resize an image.

    Does not require ``init()`` or ``initSet()`` to be called first. Returns a
    ``LoadResult`` dict identical to ``load2()`` and ``process()`` (with
    ``modelIndex == -1`` and ``procTick == 0.0``).

    Args:
        data: Input image bytes. Supports decode for jpg/jpeg, png, bmp, gif, webp, animated webp,
            apng, jxl, avif, tiff/tif, jp2/j2k, ico, tga, plus read-only cur, pnm (P1-P6), psd,
            and heif/heic (when the optional HEIF plugin is loaded). Preserves 16-bit for
            png/apng/jxl/tiff/jp2/j2k and outputs 8-bit or 12-bit for avif.
        format: Optional export format (``""`` keeps input format; read-only inputs such as
            ``pnm``/``psd``/``cur``/``heic`` default to ``png``; ``avif`` defaults to ``avif``
            when ``HAS_AVIF_ENCODE`` is True else ``webp``).
            Writable formats: ``""``, ``"jpg"``, ``"jpeg"``, ``"png"``, ``"bmp"``, ``"webp"``,
            ``"apng"``, ``"jxl"``, ``"gif"``, ``"tiff"``, ``"tif"``, ``"jp2"``, ``"j2k"``,
            ``"ico"``, ``"tga"``, and ``"avif"`` (when ``HAS_AVIF_ENCODE`` is True).
        width: Target output width in pixels (resizing occurs only when both
            ``width > 0`` and ``height > 0``).
        height: Target output height in pixels (resizing occurs only when both
            ``width > 0`` and ``height > 0``).
        autoTransform: Optional per-call EXIF/container orientation override (None uses global setting).
        quality: Optional per-call output quality (``1..100`` for ``jpg``/``webp``/``avif``/``jxl``/``gif``;
            ``100`` enables lossless mode for ``webp``/``avif``/``jxl``). ``None`` uses global/default settings.

    Returns:
        ``LoadResult`` dict (``data`` is None and ``errorCode`` is ``"unsupported"`` /
        ``"invalid_arg"`` / ``"io_error"`` / ``"oom"`` on error), or None on invalid
        Python argument types (check ``getLastError()``).
    """

def convertSlices(
    data: Union[bytes, bytearray, memoryview],
    slices: Union[int, Iterable[int]],
    format: _FORMAT = "",
    width: int = 0,
    height: int = 0,
    autoTransform: Optional[bool] = False,
    axis: Literal["y", "x"] = "y",
    quality: Optional[int] = None,
) -> Optional[LoadResult]:
    """Split an image into ``N`` slices along ``axis`` and reassemble them in the requested order.

    Does not require ``init()`` or ``initSet()`` to be called first, and releases the GIL
    for the entire decode, slice rearrangement, optional resize, and encode pipeline.
    Each slice has base size ``floor(dim / N)`` and the last slice (index ``N - 1``) absorbs
    the remainder ``dim % N``.

    Args:
        data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp,
            apng, jxl, avif; preserves 16-bit for png/apng/jxl and 12-bit for avif).
        slices: Either an ``int`` ``N`` (shorthand for reverse order ``[N-1, ..., 1, 0]``;
            ``N <= 1`` is a no-op), or a 0-based permutation of ``0..N-1`` (e.g. ``[0, 2, 1]``)
            where ``slices[i]`` specifies which source slice is placed at output position ``i``.
            Identity orders (e.g. ``N <= 1``, ``[]``, ``[0]``, ``[0, 1, 2]``) without format
            conversion, resize, or quality override return the original bytes without pixel decode/re-encode.
        format: Optional export format (``""`` keeps input format; same options as ``convert()``).
        width: Target output width in pixels applied after slice rearrangement (requires ``height > 0``).
        height: Target output height in pixels applied after slice rearrangement (requires ``width > 0``).
        autoTransform: EXIF/container orientation override. Defaults to ``False`` (matches
            ``PIL.Image.open`` raw pixel order); pass ``None`` to use global ``setAutoTransform()``,
            or ``True`` to apply orientation before slicing.
        axis: Slicing axis: ``"y"`` for horizontal strips stacked vertically (default), or
            ``"x"`` for vertical strips arranged horizontally.
        quality: Optional per-call output quality (``1..100`` for ``jpg``/``webp``/``avif``/``jxl``/``gif``;
            ``100`` enables lossless mode for ``webp``/``avif``/``jxl``). ``None`` uses global/default settings.

    Returns:
        ``LoadResult`` dict identical to ``convert()``/``load2()``, or None on invalid
        Python argument types (check ``getLastError()``).
    """

def decodeRaw(
    data: Union[bytes, bytearray, memoryview],
    maxEdge: int = 0,
    autoTransform: Optional[bool] = None,
    maxWidth: int = 0,
    maxHeight: int = 0,
    pixelFormat: _PIXEL_FORMAT = "auto",
    bitDepth: int = 8,
) -> DecodeRawResult:
    """Statelessly decode an image (first frame only for animated inputs) to contiguous 8-bit or 16-bit raw pixels.

    Does not require ``init()`` or ``initSet()`` to be called first. Supports all
    built-in formats (including JXL, AVIF, and 16-bit PNG), applies EXIF/container
    auto-orientation and wide-gamut ICC -> sRGB conversion, preserves alpha (or converts
    per ``pixelFormat``), and downscales proportionally when ``maxEdge`` / ``maxWidth`` /
    ``maxHeight > 0``.

    Args:
        data: Input image bytes.
        maxEdge: Optional maximum width/height edge in pixels (``<= 0`` disables).
        autoTransform: Optional per-call orientation override (None uses global setting).
        maxWidth: Optional maximum output width in pixels (``<= 0`` disables; downscale only).
        maxHeight: Optional maximum output height in pixels (``<= 0`` disables; downscale only).
        pixelFormat: Output layout: ``"auto"`` (default), ``"rgb"``, ``"rgba"``, ``"bgra"``, ``"auto_bgra"``,
            or ``"auto_qt"`` (8-bit -> ``rgb``/``bgra`` for Qt ``RGB888``/``ARGB32``; 16-bit -> 4-channel ``rgba``
            for Qt ``RGBX64``/``RGBA64``).
        bitDepth: Output bit depth per channel: ``8`` (default, always ``uint8``),
            ``16`` (always native-endian ``uint16``), or ``0`` (adaptive: ``16`` for
            ``> 8``-bit sources, ``8`` for 8-bit sources).

    Returns:
        ``DecodeRawResult`` dict where ``data`` is contiguous raw pixel bytes (or None
        on error), ``bitDepth`` reports the source bit depth, ``outBitDepth`` reports the
        actual output buffer bit depth (``8`` or ``16``), and ``errorCode`` provides the
        structured error code.
    """

def probe(
    data: Union[bytes, bytearray, memoryview],
    autoTransform: Optional[bool] = None,
) -> ProbeResult:
    """Read image header metadata without decoding pixels (no ``init()`` required).

    Args:
        data: Input image bytes.
        autoTransform: Optional per-call orientation override (None uses global setting).

    Returns:
        ``ProbeResult`` dict containing format, dimensions, animation info, alpha, bit depth,
        normalized ``loopCount`` (0=infinite, 1=play once/static, N=play N times), orientation,
        and structured ``errorCode``.
    """

def setMaxDecodePixels(maxPixels: int) -> int:
    """Configure the maximum decoded pixels per frame (decompression bomb guard).

    Args:
        maxPixels: Maximum pixels per frame (0 restores the 256M pixel default).

    Returns:
        0 on success, -1 on invalid value.
    """

def registerHeifLibrary(path: str) -> bool:
    """Register and load an external ``libheif`` shared library for runtime HEIF/HEIC decoding.

    Args:
        path: Absolute or system path to ``heif.dll`` / ``libheif.so.1`` / ``libheif.dylib``.

    Returns:
        True if loaded successfully, else False (check ``getLastError()``).
    """

def hasHeifPlugin() -> bool:
    """Return True if a compatible ``libheif`` shared library is loaded for HEIF/HEIC decoding."""

def getHeifVersion() -> str:
    """Return the loaded ``libheif`` version string, or ``""`` if no HEIF plugin is loaded."""

def remove(backIds: Iterable[int]) -> Optional[int]:
    """Remove tasks matching ``backIds`` from all queues (decode, proc, encode, and output).

    Args:
        backIds: Iterable of integer callback IDs to remove (e.g. list, tuple, set).

    Returns:
        0 on success, or None if not initialized, invalid argument, or ``backIds`` is empty.
    """

def removeWaitProc(backIds: Iterable[int]) -> Optional[int]:
    """Remove pending tasks matching ``backIds`` from decode and proc queues only.

    Tasks already in the encode or output queues are not removed.

    Args:
        backIds: Iterable of integer callback IDs to remove (e.g. list, tuple, set).

    Returns:
        0 on success, or None if not initialized, invalid argument, or ``backIds`` is empty.
    """

def clear() -> int:
    """Clear all pending and completed tasks from all queues.

    Returns:
        0.
    """


# ---------------------------------------------------------------------------
# Diagnostics & metadata
# ---------------------------------------------------------------------------

def getLastError() -> str:
    """Get the last error message recorded by ``sr_vulkan`` (preferring the current thread).

    Note:
        ``getLastError()`` is only updated on failure and may retain a previous error
        after a subsequent successful call. Only consult it when an API call fails,
        and prefer per-task ``errorCode`` / ``error`` fields on result dictionaries.

    Returns:
        Error message string (empty string if no error has occurred).
    """

def getVersion() -> str:
    """Get the ``sr_vulkan`` library version string.

    Project: https://github.com/moecodelab/sr-ncnn-vulkan

    Returns:
        Version string (e.g. ``"3.3.0"``).
    """

# eof
