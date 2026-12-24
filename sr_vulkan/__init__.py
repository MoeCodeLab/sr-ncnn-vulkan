from pathlib import Path
from .image import ImageUpscaleResult, upscale_image
from .video import VideoInfo, VideoUpscaleResult, probe_video, upscale_video

__all__ = [
    "get_hook_dirs",
    "upscale_image",
    "ImageUpscaleResult",
    "probe_video",
    "upscale_video",
    "VideoInfo",
    "VideoUpscaleResult",
]


def get_hook_dirs():
    package_folder = Path(__file__).parent
    return [str(package_folder.absolute())]
