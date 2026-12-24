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

try:
    from . import sr_vulkan as sr_vulkan
except ImportError:
    sr_vulkan = None  # type: ignore[assignment]
else:
    _pkg_globals = globals()
    for _name in dir(sr_vulkan):
        if _name.startswith("_") or _name in _pkg_globals:
            continue
        _pkg_globals[_name] = getattr(sr_vulkan, _name)
        __all__.append(_name)
    del _name, _pkg_globals


def get_hook_dirs():
    package_folder = Path(__file__).parent
    return [str(package_folder.absolute())]
