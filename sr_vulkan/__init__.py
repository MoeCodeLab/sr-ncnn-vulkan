from pathlib import Path
from .image import ImageUpscaleResult, upscale_image
from .video import (
    FfmpegCapabilities,
    FfprobeNotFoundError,
    IncompatibleSubtitleError,
    ManifestMismatchError,
    SegmentConfig,
    VfrConfirmationRequiredError,
    VideoEncodeConfig,
    VideoInfo,
    VideoProgress,
    VideoSegmentInfo,
    VideoTaskController,
    VideoUpscaleResult,
    probe_ffmpeg_capabilities,
    probe_video,
    upscale_video,
    upscale_video_segmented,
)

__all__ = [
    "get_hook_dirs",
    "upscale_image",
    "ImageUpscaleResult",
    "probe_ffmpeg_capabilities",
    "FfmpegCapabilities",
    "probe_video",
    "upscale_video",
    "upscale_video_segmented",
    "VideoEncodeConfig",
    "SegmentConfig",
    "VideoInfo",
    "VideoProgress",
    "VideoSegmentInfo",
    "VideoTaskController",
    "VideoUpscaleResult",
    "FfprobeNotFoundError",
    "VfrConfirmationRequiredError",
    "IncompatibleSubtitleError",
    "ManifestMismatchError",
]


def get_hook_dirs():
    package_folder = Path(__file__).parent
    return [str(package_folder.absolute())]
