"""One-call file-to-file image super-resolution helper powered by ``sr_vulkan.process``."""

import os
from pathlib import Path
import sys
import tempfile
from typing import Any, Optional, Union

if sys.version_info >= (3, 8):
    from typing import TypedDict
else:
    from typing_extensions import TypedDict


class ImageUpscaleResult(TypedDict):
    """Result summary returned by ``upscale_image()``."""

    outputPath: str
    format: str
    inFormat: str
    inWidth: int
    inHeight: int
    outWidth: int
    outHeight: int
    bitDepth: int
    modelIndex: int
    isAnimated: bool
    tick: float
    decodeTick: float
    procTick: float
    encodeTick: float


_EXT_TO_FORMAT = {
    ".jpg": "jpg",
    ".jpeg": "jpeg",
    ".png": "png",
    ".bmp": "bmp",
    ".webp": "webp",
    ".apng": "apng",
    ".jxl": "jxl",
    ".avif": "avif",
    ".gif": "gif",
    ".tif": "tiff",
    ".tiff": "tiff",
    ".jp2": "jp2",
    ".j2k": "j2k",
    ".ico": "ico",
    ".tga": "tga",
}


_READ_ONLY_EXTENSIONS = frozenset({
    ".heic",
    ".heif",
    ".cur",
    ".pnm",
    ".pbm",
    ".pgm",
    ".ppm",
    ".psd",
})


def _infer_format(output_path: Path, explicit_format: Optional[str]) -> str:
    if explicit_format is not None:
        return explicit_format
    suffix = output_path.suffix.lower()
    if not suffix:
        return ""
    fmt = _EXT_TO_FORMAT.get(suffix)
    if fmt is not None:
        return fmt
    if suffix in _READ_ONLY_EXTENSIONS:
        raise ValueError(
            f"Unsupported output image format for read-only extension '{output_path.suffix}'; "
            "use a writable output extension or pass format=... explicitly."
        )
    raise ValueError(
        f"Unsupported output image extension '{output_path.suffix}'; "
        "use a supported output extension or pass format=... explicitly."
    )


def _atomic_write_bytes(target: Path, payload: bytes) -> None:
    parent = target.parent if target.parent and str(target.parent) not in ("", ".") else Path(".")
    if parent != Path("."):
        parent.mkdir(parents=True, exist_ok=True)
    tmp_path: Optional[Path] = None
    try:
        with tempfile.NamedTemporaryFile(
            mode="wb",
            dir=str(parent),
            prefix=f".{target.stem}.",
            suffix=f".tmp{target.suffix}",
            delete=False,
        ) as fh:
            tmp_path = Path(fh.name)
            fh.write(payload)
        os.replace(str(tmp_path), str(target))
        tmp_path = None
    finally:
        if tmp_path is not None:
            try:
                tmp_path.unlink()
            except OSError:
                pass


_SOFTWARE_GPU_MARKERS = ("LLVM", "MICROSOFT BASIC RENDER DRIVER", "SWIFTSHADER")


def _is_software_gpu(name: str) -> bool:
    upper = (name or "").upper()
    return any(marker in upper for marker in _SOFTWARE_GPU_MARKERS)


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


def _ensure_initialized(
    sr_mod: Any,
    model_path: Optional[Union[str, Path]] = None,
    gpu_id: Optional[int] = None,
    cpu_num: int = 0,
) -> None:
    status = sr_mod.init()
    if model_path is not None:
        path_rc = sr_mod.setModelPath(str(model_path))
        if path_rc != 0:
            raise RuntimeError(f"sr_vulkan setModelPath failed: {sr_mod.getLastError()}")

    gpu_infos = sr_mod.getGpuInfo()
    if gpu_id is None:
        use_cpu = status < 0 or not gpu_infos or (len(gpu_infos) == 1 and _is_software_gpu(gpu_infos[0]))
        if use_cpu:
            threads = cpu_num if cpu_num > 0 else sr_mod.getCpuCoreNum()
            code = sr_mod.initSet(-1, threads)
        else:
            code = sr_mod.initSet(0)
    else:
        code = sr_mod.initSet(int(gpu_id), int(cpu_num)) if int(gpu_id) < 0 else sr_mod.initSet(int(gpu_id))

    if code != 0:
        raise RuntimeError(f"sr_vulkan initSet failed: {sr_mod.getLastError()}")


def upscale_image(
    input_path: Union[str, Path],
    output_path: Union[str, Path],
    model_index: Optional[int] = None,
    *,
    scale: float = 0.0,
    width: int = 0,
    height: int = 0,
    format: Optional[str] = None,
    tile_size: int = 0,
    quality: Optional[int] = None,
    model_path: Optional[Union[str, Path]] = None,
    gpu_id: Optional[int] = None,
    cpu_num: int = 0,
    auto_init: bool = True,
    sr_module: Any = None,
) -> ImageUpscaleResult:
    """Synchronously upscale an image file and write the result to ``output_path``.

    Supports both zero-boilerplate one-line calls (auto-initializing Vulkan/CPU when
    ``auto_init=True``) and repeated calls inside an already initialized session.

    Args:
        input_path: Path to the input image file.
        output_path: Path to the output image file. Output format is automatically
            inferred from the file extension unless ``format`` is explicitly provided.
        model_index: Built-in ``MODEL_*`` constant or custom index from ``registerModel()``.
            Defaults to ``MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X`` (works on both GPU and CPU).
        scale: Target upscale ratio (> 0). If omitted along with ``width``/``height``,
            uses the selected model's native scale factor.
        width: Optional exact target output width in pixels (must be paired with ``height``).
        height: Optional exact target output height in pixels (must be paired with ``width``).
        format: Optional explicit export format (``"jpg"``, ``"jpeg"``, ``"png"``, ``"bmp"``,
            ``"webp"``, ``"apng"``, ``"jxl"``, ``"avif"``, ``"gif"``, ``"tiff"``, ``"tif"``,
            ``"jp2"``, ``"j2k"``, ``"ico"``, ``"tga"``, or ``""`` to preserve input format).
            When omitted (``None``), inferred from ``output_path``'s extension (no extension
            preserves the input format; unknown or read-only extensions such as ``.heic``
            raise ``ValueError`` before processing). An explicit ``format`` takes precedence
            over the extension.
        tile_size: Optional SR tile size (0 = auto).
        quality: Optional per-call output quality (1..100 for jpg/webp/avif/jxl/gif;
            None uses global/default quality settings).
        model_path: Optional model root directory passed to ``setModelPath()``.
        gpu_id: Optional GPU index (``>= 0``) or ``-1`` for CPU when auto-initializing.
            ``None`` auto-selects GPU 0 and falls back to CPU if unavailable.
        cpu_num: Optional CPU thread count in CPU mode (0 = auto).
        auto_init: Automatically call ``init()`` / ``initSet()`` if not yet initialized
            (idempotent no-op if already initialized; default True).
        sr_module: Optional override for the native ``sr_vulkan`` module (for testing).

    Returns:
        ``ImageUpscaleResult`` dictionary with output path, dimensions, bit depth, and timings.
    """
    if width < 0 or height < 0 or (width > 0) != (height > 0):
        raise ValueError("width and height must both be > 0 when specified")
    if quality is not None and (isinstance(quality, bool) or not isinstance(quality, int) or not (1 <= quality <= 100)):
        raise ValueError("quality must be an int in range 1..100")

    in_file = Path(input_path)
    out_file = Path(output_path)
    out_fmt = _infer_format(out_file, format)
    if not in_file.is_file():
        raise FileNotFoundError(f"Input image not found: {in_file}")

    if sr_module is None:
        from . import _require_native_module
        sr_module = _require_native_module()

    if auto_init:
        _ensure_initialized(sr_module, model_path=model_path, gpu_id=gpu_id, cpu_num=cpu_num)
    elif model_path is not None:
        path_rc = sr_module.setModelPath(str(model_path))
        if path_rc != 0:
            raise RuntimeError(f"sr_vulkan setModelPath failed: {sr_module.getLastError()}")

    if model_index is None:
        model_index = getattr(sr_module, "MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X")

    data = in_file.read_bytes()

    extra_kwargs = {"quality": int(quality)} if quality is not None else {}
    if width > 0 and height > 0:
        res = sr_module.process(
            data,
            int(model_index),
            width=int(width),
            height=int(height),
            format=out_fmt,
            tileSize=int(tile_size),
            **extra_kwargs,
        )
    else:
        effective_scale = float(scale) if scale and scale > 0 else _resolve_model_native_scale(sr_module, int(model_index))
        res = sr_module.process(
            data,
            int(model_index),
            scale=effective_scale,
            format=out_fmt,
            tileSize=int(tile_size),
            **extra_kwargs,
        )

    if not res or not res.get("data"):
        err = (res.get("error") if isinstance(res, dict) else "") or sr_module.getLastError()
        raise RuntimeError(f"upscale_image failed: {err}")

    _atomic_write_bytes(out_file, res["data"])

    return ImageUpscaleResult(
        outputPath=str(out_file),
        format=str(res.get("format", "")),
        inFormat=str(res.get("inFormat", "")),
        inWidth=int(res.get("inWidth", 0)),
        inHeight=int(res.get("inHeight", 0)),
        outWidth=int(res.get("outWidth", 0)),
        outHeight=int(res.get("outHeight", 0)),
        bitDepth=int(res.get("bitDepth", 8)),
        modelIndex=int(res.get("modelIndex", model_index)),
        isAnimated=bool(res.get("isAnimated", False)),
        tick=float(res.get("tick", 0.0)),
        decodeTick=float(res.get("decodeTick", 0.0)),
        procTick=float(res.get("procTick", 0.0)),
        encodeTick=float(res.get("encodeTick", 0.0)),
    )
