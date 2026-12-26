from pathlib import Path
from typing import Any, Dict, Optional
import warnings
from .image import ImageUpscaleResult, upscale_image
from .video import VideoInfo, VideoUpscaleResult, probe_video, upscale_video

__all__ = [
    "get_hook_dirs",
    "get_import_error",
    "get_heif_plugin_status",
    "upscale_image",
    "ImageUpscaleResult",
    "probe_video",
    "upscale_video",
    "VideoInfo",
    "VideoUpscaleResult",
]

_IMPORT_ERROR: Optional[ImportError] = None
_HEIF_PLUGIN_STATUS: Dict[str, Any] = {
    "status": "not_checked",
    "error": "",
    "libraryPath": "",
}


def _discover_heif_plugin(sr_mod: Any) -> Dict[str, Any]:
    """Attempt to load and register the optional ``sr_vulkan_plugin_heif`` decoder plugin."""
    status: Dict[str, Any] = {
        "status": "not_installed",
        "error": "",
        "libraryPath": "",
    }
    if not hasattr(sr_mod, "registerHeifLibrary"):
        status["status"] = "unsupported"
        return status

    try:
        import sr_vulkan_plugin_heif as _sr_heif_plugin
    except ModuleNotFoundError as exc:
        if exc.name == "sr_vulkan_plugin_heif":
            return status
        status["status"] = "load_error"
        status["error"] = f"{type(exc).__name__}: {exc}"
        warnings.warn(
            f"sr_vulkan: optional HEIF plugin failed to import ({status['error']}); "
            "other image formats remain available.",
            RuntimeWarning,
            stacklevel=2,
        )
        return status
    except Exception as exc:
        status["status"] = "load_error"
        status["error"] = f"{type(exc).__name__}: {exc}"
        warnings.warn(
            f"sr_vulkan: optional HEIF plugin failed to import ({status['error']}); "
            "other image formats remain available.",
            RuntimeWarning,
            stacklevel=2,
        )
        return status

    try:
        heif_lib = _sr_heif_plugin.get_library_path()
    except Exception as exc:
        status["status"] = "load_error"
        status["error"] = f"get_library_path failed: {type(exc).__name__}: {exc}"
        warnings.warn(
            f"sr_vulkan: optional HEIF plugin failed ({status['error']}); "
            "other image formats remain available.",
            RuntimeWarning,
            stacklevel=2,
        )
        return status

    if not heif_lib:
        status["status"] = "load_error"
        status["error"] = "sr_vulkan_plugin_heif.get_library_path() returned an empty path"
        warnings.warn(
            f"sr_vulkan: optional HEIF plugin returned no library path; "
            "other image formats remain available.",
            RuntimeWarning,
            stacklevel=2,
        )
        return status

    lib_path = str(heif_lib)
    status["libraryPath"] = lib_path
    try:
        registered = bool(sr_mod.registerHeifLibrary(lib_path))
    except Exception as exc:
        status["status"] = "register_failed"
        status["error"] = f"{type(exc).__name__}: {exc}"
        warnings.warn(
            f"sr_vulkan: failed to register HEIF library '{lib_path}' ({status['error']}); "
            "other image formats remain available.",
            RuntimeWarning,
            stacklevel=2,
        )
        return status

    if not registered:
        err = ""
        if hasattr(sr_mod, "getLastError"):
            try:
                err = str(sr_mod.getLastError() or "")
            except Exception:
                err = ""
        status["status"] = "register_failed"
        status["error"] = err or "registerHeifLibrary returned False"
        warnings.warn(
            f"sr_vulkan: failed to register HEIF library '{lib_path}' ({status['error']}); "
            "other image formats remain available.",
            RuntimeWarning,
            stacklevel=2,
        )
        return status

    status["status"] = "loaded"
    return status


try:
    from . import sr_vulkan as sr_vulkan
except ImportError as _exc:
    _IMPORT_ERROR = _exc
    sr_vulkan = None  # type: ignore[assignment]
else:
    _pkg_globals = globals()
    for _name in dir(sr_vulkan):
        if _name.startswith("_") or _name in _pkg_globals:
            continue
        _pkg_globals[_name] = getattr(sr_vulkan, _name)
        __all__.append(_name)
    del _name, _pkg_globals

    # Auto-discover optional external HEIF/HEIC decoder plugin if installed
    _HEIF_PLUGIN_STATUS = _discover_heif_plugin(sr_vulkan)


def get_import_error() -> Optional[ImportError]:
    """Return the original ``ImportError`` if the native extension failed to load, else None."""
    return _IMPORT_ERROR


def get_heif_plugin_status() -> Dict[str, Any]:
    """Return a copy of the optional HEIF plugin auto-discovery status dict."""
    return dict(_HEIF_PLUGIN_STATUS)


def _require_native_module() -> Any:
    """Return the loaded native ``sr_vulkan`` extension or raise an informative ``ImportError``."""
    if sr_vulkan is None:
        if _IMPORT_ERROR is not None:
            raise ImportError(
                f"Failed to load native sr_vulkan extension: {_IMPORT_ERROR}"
            ) from _IMPORT_ERROR
        raise ImportError("Native sr_vulkan extension is not available.")
    return sr_vulkan


def get_hook_dirs():
    package_folder = Path(__file__).parent
    return [str(package_folder.absolute())]
