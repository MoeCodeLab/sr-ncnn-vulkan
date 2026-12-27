#ifndef SR_PY_H
#define SR_PY_H

#define PY_SSIZE_T_CLEAN
#if defined(SR_USE_LIMITED_API) && !defined(Py_LIMITED_API)
#define Py_LIMITED_API 0x03080000
#endif
#include <Python.h>
#include <mutex>
#include "sr_main.h"
#include "sr_anim.h"

static void sr_py_atexit_handler(void)
{
    sr_stop(true);
}

static PyObject*
sr_py_init(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_debug(PyObject* self, PyObject* args);

static PyObject*
sr_py_get_model_name(PyObject* self, PyObject* args);

static PyObject*
sr_py_get_model_list(PyObject* self, PyObject* args);

static PyObject*
sr_py_register_model(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_unregister_model(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_set_thread_num(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_init_set(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_set_webp_quality(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_avif_quality(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_avif_speed(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_jpeg_quality(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_jxl_quality(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_gif_quality(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_auto_transform(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_realcugan_syncgap(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_model_cache_size(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_get_model_cache_size(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_queue_limits(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_get_queue_limits(PyObject* self, PyObject* args);

static PyObject*
sr_py_clear (PyObject* self, PyObject* args);

static PyObject*
sr_py_get_error(PyObject* self, PyObject* args);

static PyObject*
sr_py_remove_wait(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_remove(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_add(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_process(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_process_raw(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_convert(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_convert_slices(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_decode_raw(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_probe(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_set_max_decode_pixels(PyObject* self, PyObject* args);

static PyObject*
sr_py_register_heif_library(PyObject* self, PyObject* args);

static PyObject*
sr_py_has_heif_plugin(PyObject* self, PyObject* args);

static PyObject*
sr_py_get_heif_version(PyObject* self, PyObject* args);

// Deprecated: use sr_py_load2() instead.
static PyObject*
sr_py_load(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_load2(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_stop(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_get_gpu_core(PyObject* self, PyObject* args, PyObject* kwargs);

static PyObject*
sr_py_get_cpu_core(PyObject* self, PyObject* args);

static PyObject*
sr_py_version(PyObject* self, PyObject* args);

static PyObject*
sr_py_set_path(PyObject* self, PyObject* args);

static PyObject*
sr_py_get_info(PyObject* self, PyObject* args);

PyMODINIT_FUNC
PyInit_sr_vulkan(void);

static PyMethodDef SrMethods[] = {
    {"init", sr_py_init, METH_VARARGS,
     "init() -> int\n\n"
     "Initialize ncnn and the Vulkan GPU instance.\n"
     "Returns:\n"
     "    0 on success (or if already initialized), or < 0 on Vulkan/GPU init failure\n"
     "    (CPU mode can still be used via initSet(gpuId=-1)).\n"},
    {"setThreadNum", (PyCFunction)sr_py_set_thread_num, METH_VARARGS | METH_KEYWORDS,
     "setThreadNum(decodeNum, procNum, encodeNum) -> int\n\n"
     "Set worker thread counts for decode, proc, and encode stages.\n"
     "Must be called after init() and before initSet().\n"
     "Pass (0, 0, 0) to enable sync-only mode without background queue threads.\n"
     "Args:\n"
     "    decodeNum: Number of decode threads (0..128; 0 uses default 1 unless all three are 0).\n"
     "    procNum: Number of inference threads (0..128; 0 uses default 1 unless all three are 0).\n"
     "    encodeNum: Number of encode threads (0..128; 0 uses default 1 unless all three are 0).\n"
     "Returns:\n"
     "    0 on success, -1 if not initialized / already initSet / out of range, -2 on invalid args.\n"},
    {"initSet", (PyCFunction)sr_py_init_set, METH_VARARGS | METH_KEYWORDS,
     "initSet(gpuId, cpuNum=0, noDefaultPath=0) -> int\n\n"
     "Configure compute device and start worker threads.\n"
     "Must be called after init().\n"
     "Args:\n"
     "    gpuId: GPU index from getGpuInfo(), or -1 for CPU mode (auto-falls back to -1 if no GPU).\n"
     "    cpuNum: Optional CPU thread count in CPU mode (0..128; 0 uses max(1, cpu_count // 2)).\n"
     "    noDefaultPath: Optional (0 or non-zero). If 0 and setModelPath() was not called,\n"
     "        uses the sr_vulkan package directory as the default model search path.\n"
     "Returns:\n"
     "    0 on success (or if already initialized), -1 on error (check getLastError()).\n"},
    {"setWebpQuality", (PyCFunction)sr_py_set_webp_quality, METH_VARARGS,
     "setWebpQuality(quality) -> int\n\n"
     "Set WebP output encoding quality (positional argument only).\n"
     "Args:\n"
     "    quality: Quality from 1 to 99 (lossy WebP) or 100 (lossless WebP, default 80).\n"
     "Returns:\n"
     "    0 on success, -1 if quality is out of range (1..100) or invalid.\n"},
    {"setAvifQuality", (PyCFunction)sr_py_set_avif_quality, METH_VARARGS,
     "setAvifQuality(quality) -> int\n\n"
     "Set AVIF output encoding quality (positional argument only).\n"
     "Args:\n"
     "    quality: Quality from 1 to 100 (100 = lossless, default 75).\n"
     "Returns:\n"
     "    0 on success, -1 if quality is out of range (1..100) or invalid.\n"},
    {"setAvifSpeed", (PyCFunction)sr_py_set_avif_speed, METH_VARARGS,
     "setAvifSpeed(speed) -> int\n\n"
     "Set AVIF output encoding speed preset (positional argument only).\n"
     "Args:\n"
     "    speed: Speed from 0 (slowest, best compression) to 10 (fastest, default 6).\n"
     "Returns:\n"
     "    0 on success, -1 if speed is out of range (0..10) or invalid.\n"},
    {"setJpegQuality", (PyCFunction)sr_py_set_jpeg_quality, METH_VARARGS,
     "setJpegQuality(quality) -> int\n\n"
     "Set JPEG output encoding quality (positional argument only).\n"
     "Args:\n"
     "    quality: Quality from 1 to 100 (default 85).\n"
     "Returns:\n"
     "    0 on success, -1 if quality is out of range (1..100) or invalid.\n"},
    {"setJxlQuality", (PyCFunction)sr_py_set_jxl_quality, METH_VARARGS,
     "setJxlQuality(quality) -> int\n\n"
     "Set JPEG XL output encoding quality (positional argument only).\n"
     "Args:\n"
     "    quality: Quality from 1 to 99 (lossy via Butteraugli distance; 90 = distance 1.0, default 90) or 100 (lossless).\n"
     "Returns:\n"
     "    0 on success, -1 if quality is out of range (1..100) or invalid.\n"},
    {"setGifQuality", (PyCFunction)sr_py_set_gif_quality, METH_VARARGS,
     "setGifQuality(quality) -> int\n\n"
     "Set GIF output quantization quality (positional argument only).\n"
     "Args:\n"
     "    quality: Quality from 1 to 100 (default 90).\n"
     "Returns:\n"
     "    0 on success, -1 if quality is out of range (1..100) or invalid.\n"},
    {"setAutoTransform", (PyCFunction)sr_py_set_auto_transform, METH_VARARGS,
     "setAutoTransform(flag) -> int\n\n"
     "Enable or disable automatic EXIF orientation transform on decode (positional argument only).\n"
     "Args:\n"
     "    flag: True to auto-orient images using EXIF metadata (default True), False to disable.\n"
     "Returns:\n"
     "    0 on success, -1 on invalid argument.\n"},
    {"setRealcuganSyncgap", (PyCFunction)sr_py_set_realcugan_syncgap, METH_VARARGS,
     "setRealcuganSyncgap(syncgap) -> int\n\n"
     "Set Real-CUGAN tile syncgap mode (positional argument only).\n"
     "Args:\n"
     "    syncgap: 1 (slow, highest quality, default), 2 (medium), or 3 (fast).\n"
     "Returns:\n"
     "    0 on success, -1 if syncgap is out of range (1..3) or invalid.\n"},
    {"setModelCacheSize", (PyCFunction)sr_py_set_model_cache_size, METH_VARARGS | METH_KEYWORDS,
     "setModelCacheSize(size) -> int\n\n"
     "Set the maximum number of loaded models retained in the shared LRU cache.\n"
     "If the new limit is smaller than the current cached count, least-recently-used models are evicted immediately.\n"
     "Args:\n"
     "    size: Maximum cached model count (>= 0; default 6; 0 disables model caching and clears existing entries).\n"
     "Returns:\n"
     "    0 on success, -1 if size < 0 or invalid.\n"},
    {"getModelCacheSize", (PyCFunction)sr_py_get_model_cache_size, METH_NOARGS,
     "getModelCacheSize() -> int\n\n"
     "Get the current maximum number of loaded models retained in the shared LRU cache.\n"
     "Returns:\n"
     "    Current LRU cache capacity (default 6; 0 means caching is disabled).\n"},
    {"setQueueLimits", (PyCFunction)sr_py_set_queue_limits, METH_VARARGS | METH_KEYWORDS,
     "setQueueLimits(maxTasks=0, maxBytes=0) -> int\n\n"
     "Configure backpressure limits for in-flight tasks in the asynchronous add()/load2() pipeline.\n"
     "When a limit is reached, add() fails immediately (non-blocking) with -4 and\n"
     "getLastError() == 'async queue limit exceeded'.\n"
     "Args:\n"
     "    maxTasks: Maximum in-flight tasks across decode/proc/encode/output queues (0 = unlimited, default 0).\n"
     "    maxBytes: Admission/payload soft budget in bytes (0 = unlimited, default 0). Checked against\n"
     "        compressed input size on add(), updated to encoded output size after encode (decoded frames\n"
     "        and VRAM are not included; an admitted task whose output exceeds maxBytes still completes\n"
     "        while blocking subsequent submits until drained). Pair with maxTasks to bound total memory.\n"
     "Returns:\n"
     "    0 on success, -1 on invalid argument.\n"},
    {"getQueueLimits", (PyCFunction)sr_py_get_queue_limits, METH_NOARGS,
     "getQueueLimits() -> dict\n\n"
     "Get current async queue limits and live in-flight backlog counts.\n"
     "Returns:\n"
     "    Dict with keys 'maxTasks' (int), 'maxBytes' (int), 'inflightTasks' (int), 'inflightBytes' (int).\n"},
    {"add", (PyCFunction)sr_py_add, METH_VARARGS | METH_KEYWORDS,
     "add(data, modelIndex, backId, scale, format='', tileSize=0, quality=None) -> int\n"
     "add(data, modelIndex, backId, width, height, format='', tileSize=0, quality=None) -> int\n\n"
     "Enqueue an asynchronous super-resolution (or resize/format-conversion) task.\n"
     "Args:\n"
     "    data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp, apng, jxl, avif).\n"
     "    modelIndex: Built-in MODEL_* constant, custom index from registerModel() (index + 1 for TTA),\n"
     "        or < 0 to skip SR inference and only resize/convert.\n"
     "    backId: User-defined integer callback ID returned with the result in load2() (or deprecated load()).\n"
     "    scale: Target upscale ratio (> 0; mutually exclusive with width/height).\n"
     "    width, height: Target output dimensions in pixels (> 0; mutually exclusive with scale).\n"
     "    format: Optional export format ('' keeps input format; gif defaults to webp).\n"
     "        Supported: '', 'jpg', 'jpeg', 'png', 'bmp', 'webp', 'apng', 'jxl', and 'avif' (when HAS_AVIF_ENCODE is True).\n"
     "    tileSize: Optional tile size (0 = auto-select by model and GPU memory; lower reduces memory).\n"
     "    quality: Optional per-call output quality (1..100, applies to jpg/webp/avif/jxl; 100 = lossless for webp/avif/jxl).\n"
     "        None (default) uses global/default quality settings.\n"
     "Returns:\n"
     "    Positive task ID (> 0) on success; -1 if not initialized, sync-only mode, or invalid scale/format/quality;\n"
     "    -2 on invalid parameters; -3 on invalid data/OOM; -4 if async queue limits are exceeded.\n"},
    {"process", (PyCFunction)sr_py_process, METH_VARARGS | METH_KEYWORDS,
     "process(data, modelIndex, scale, format='', tileSize=0, quality=None) -> dict | None\n"
     "process(data, modelIndex, width, height, format='', tileSize=0, quality=None) -> dict | None\n\n"
     "Synchronously run super-resolution (or resize/format-conversion) and return a load2()-compatible dict.\n"
     "Args:\n"
     "    data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp, apng, jxl, avif; 8/16-bit).\n"
     "    modelIndex: Built-in MODEL_* constant, custom index from registerModel() (index + 1 for TTA),\n"
     "        or < 0 to skip SR inference and only resize/convert.\n"
     "    scale: Target upscale ratio (> 0; mutually exclusive with width/height).\n"
     "    width, height: Target output dimensions in pixels (> 0; mutually exclusive with scale).\n"
     "    format: Optional export format ('' keeps input format; gif defaults to webp).\n"
     "        Supported: '', 'jpg', 'jpeg', 'png', 'bmp', 'webp', 'apng', 'jxl', and 'avif' (when HAS_AVIF_ENCODE is True).\n"
     "    tileSize: Optional tile size (0 = auto-select by model and GPU memory; lower reduces memory).\n"
     "    quality: Optional per-call output quality (1..100, applies to jpg/webp/avif/jxl; 100 = lossless for webp/avif/jxl).\n"
     "        None (default) uses global/default quality settings.\n"
     "Returns:\n"
     "    Dict with the same keys as load2() (including 'bitDepth'), or None if not initialized or invalid args.\n"},
    {"processRaw", (PyCFunction)sr_py_process_raw, METH_VARARGS | METH_KEYWORDS,
     "processRaw(data, width, height, channels, modelIndex, scale=0.0, outWidth=0, outHeight=0, bitDepth=8, tileSize=0) -> dict | None\n\n"
     "Synchronously run super-resolution directly on raw interleaved RGB/RGBA pixel bytes (no image decode/encode).\n"
     "Args:\n"
     "    data: Raw pixel buffer (bytes/bytearray/memoryview) of length width * height * channels * (bitDepth // 8).\n"
     "    width, height: Input frame dimensions in pixels (> 0).\n"
     "    channels: Channel count (3 for RGB, 4 for RGBA).\n"
     "    modelIndex: Built-in MODEL_* constant, custom index from registerModel() (index + 1 for TTA),\n"
     "        or < 0 to skip SR inference and only resize.\n"
     "    scale: Target upscale ratio (> 0; ignored when both outWidth and outHeight > 0).\n"
     "    outWidth, outHeight: Optional exact output dimensions in pixels (> 0).\n"
     "    bitDepth: Input/output bit depth per channel (8 for uint8, 16 for native-endian uint16; default 8).\n"
     "    tileSize: Optional tile size (0 = auto-select by model and GPU memory).\n"
     "Returns:\n"
     "    Dict with load2()-compatible keys plus 'channels' and 'bitDepth', where 'data' is raw RGB/RGBA bytes,\n"
     "    or None if not initialized or invalid args.\n"},
    {"convert", (PyCFunction)sr_py_convert, METH_VARARGS | METH_KEYWORDS,
     "convert(data, format='', width=0, height=0, autoTransform=None, quality=None) -> dict | None\n\n"
     "Synchronously convert image format and/or resize an image (does not require init/initSet),\n"
     "returning a load2()-compatible dict.\n"
     "Args:\n"
     "    data: Input image bytes (supports jpg/jpeg, png, bmp, gif, webp, animated webp, apng, jxl, avif; 8/10/12/16-bit).\n"
     "    format: Optional export format ('' keeps input format; gif defaults to webp; avif defaults to avif if HAS_AVIF_ENCODE else webp).\n"
     "        Supported: '', 'jpg', 'jpeg', 'png', 'bmp', 'webp', 'apng', 'jxl', and 'avif' (when HAS_AVIF_ENCODE is True).\n"
     "    width: Optional target width in pixels (resize occurs only when both width > 0 and height > 0).\n"
     "    height: Optional target height in pixels (resize occurs only when both width > 0 and height > 0).\n"
     "    autoTransform: Optional per-call EXIF/container orientation override (None uses global setting).\n"
     "    quality: Optional per-call output quality (1..100, applies to jpg/webp/avif/jxl; 100 = lossless for webp/avif/jxl).\n"
     "        None (default) uses global/default quality settings.\n"
     "Returns:\n"
     "    Dict with the same keys as load2() ('data' is None and 'errorCode' is 'unsupported'/'invalid_arg'/'io_error'/'oom' on error),\n"
     "    or None on Python argument-type failure.\n"},
    {"convertSlices", (PyCFunction)sr_py_convert_slices, METH_VARARGS | METH_KEYWORDS,
     "convertSlices(data, slices, format='', width=0, height=0, autoTransform=False, axis='y', quality=None) -> dict | None\n\n"
     "Split an image into N slices along `axis` (the last slice absorbs remainder dim % N)\n"
     "and reassemble them in the requested 0-based order with GIL released (does not require init/initSet).\n"
     "Args:\n"
     "    data: Input image bytes (bytes/bytearray/memoryview).\n"
     "    slices: Either an int N (shorthand for reverse order [N-1, ..., 1, 0]; N <= 1 is a no-op),\n"
     "        or a 0-based permutation of 0..N-1 (e.g. [0, 2, 1]) where slices[i] is the source slice\n"
     "        placed at output position i. Identity orders without format/resize/quality bypass decode/re-encode.\n"
     "    format: Optional export format ('' keeps input format; same options as convert()).\n"
     "    width, height: Optional target resize dimensions applied after slice rearrangement.\n"
     "    autoTransform: EXIF/container orientation handling (default False to match PIL raw pixel layout;\n"
     "        pass None to use global setAutoTransform(), or True to apply orientation before slicing).\n"
     "    axis: Slicing axis: 'y' for horizontal strips stacked vertically (default) or 'x' for vertical strips.\n"
     "    quality: Optional per-call output quality (1..100, applies to jpg/webp/avif/jxl; 100 = lossless for webp/avif/jxl).\n"
     "        None (default) uses global/default quality settings.\n"
     "Returns:\n"
     "    Dict with the same keys as load2()/convert(), or None on Python argument-type failure.\n"},
    {"decodeRaw", (PyCFunction)sr_py_decode_raw, METH_VARARGS | METH_KEYWORDS,
     "decodeRaw(data, maxEdge=0, autoTransform=None, maxWidth=0, maxHeight=0, pixelFormat='auto', bitDepth=8) -> dict\n\n"
     "Statelessly decode an image (first frame only for animated inputs) to contiguous 8-bit or 16-bit raw pixels without init/initSet.\n"
     "Args:\n"
     "    data: Input image bytes.\n"
     "    maxEdge: Optional maximum width/height edge in pixels (<= 0 disables).\n"
     "    autoTransform: Optional per-call EXIF/container orientation override (None uses global setting).\n"
     "    maxWidth: Optional maximum output width in pixels (<= 0 disables; downscale only).\n"
     "    maxHeight: Optional maximum output height in pixels (<= 0 disables; downscale only).\n"
     "    pixelFormat: Output layout: 'auto' (default), 'rgb', 'rgba', 'bgra', 'auto_bgra', or 'auto_qt'\n"
     "        ('auto_qt': 8-bit -> rgb/bgra for Qt RGB888/ARGB32; 16-bit -> 4ch rgba for Qt RGBX64/RGBA64).\n"
     "    bitDepth: Output bit depth per channel: 8 (default, uint8), 16 (native uint16), or 0 (adaptive).\n"
     "Returns:\n"
     "    Dict with keys 'data' (bytes | None), 'width', 'height', 'channels', 'pixelFormat',\n"
     "    'origWidth', 'origHeight', 'bitDepth', 'outBitDepth', 'hasAlpha', 'format', 'isAnimated', 'error', and 'errorCode'.\n"},
    {"probe", (PyCFunction)sr_py_probe, METH_VARARGS | METH_KEYWORDS,
     "probe(data, autoTransform=None) -> dict\n\n"
     "Read image header metadata without decoding pixels (no init/initSet required).\n"
     "Args:\n"
     "    data: Input image bytes.\n"
     "    autoTransform: Optional orientation override (None uses global setting).\n"
     "Returns:\n"
     "    Dict with keys 'format', 'width', 'height', 'origWidth', 'origHeight', 'isAnimated',\n"
     "    'frameCount', 'hasAlpha', 'bitDepth', 'loopCount', 'orientation', 'error', 'errorCode'.\n"},
    {"setMaxDecodePixels", (PyCFunction)sr_py_set_max_decode_pixels, METH_VARARGS,
     "setMaxDecodePixels(maxPixels) -> int\n\n"
     "Configure maximum decoded pixels per frame (decompression bomb guard).\n"
     "Pass 0 to restore default (256M pixels). Returns 0 on success, -1 on invalid value.\n"},
    {"getGpuInfo", (PyCFunction)sr_py_get_info, METH_VARARGS,
     "getGpuInfo() -> list[str] | None\n\n"
     "Get the list of available Vulkan GPU device names.\n"
     "Returns:\n"
     "    List of GPU names (empty list if none found), or None if init() has not been called.\n"},
    {"getGpuCoreNum", (PyCFunction)sr_py_get_gpu_core, METH_VARARGS | METH_KEYWORDS,
     "getGpuCoreNum(gpuId=0) -> int\n\n"
     "Get the Vulkan compute queue count for a GPU.\n"
     "Args:\n"
     "    gpuId: GPU index from getGpuInfo() (default 0).\n"
     "Returns:\n"
     "    Compute queue count, or 0 if not initialized or gpuId is out of range.\n"},
    {"getCpuCoreNum", (PyCFunction)sr_py_get_cpu_core, METH_VARARGS,
     "getCpuCoreNum() -> int\n\n"
     "Get the number of CPU cores reported by ncnn.\n"
     "Returns:\n"
     "    CPU core count, or 0 if init() has not been called.\n"},
    {"remove", (PyCFunction)sr_py_remove, METH_VARARGS | METH_KEYWORDS,
     "remove(backIds) -> int | None\n\n"
     "Remove tasks matching backIds from all queues (decode, proc, encode, and output).\n"
     "Args:\n"
     "    backIds: Iterable of integer callback IDs to remove (e.g. list, tuple, set).\n"
     "Returns:\n"
     "    0 on success, or None if not initialized, invalid argument, or backIds is empty.\n"},
    {"clear", (PyCFunction)sr_py_clear, METH_VARARGS,
     "clear() -> int\n\n"
     "Clear all pending and completed tasks from all queues.\n"
     "Returns:\n"
     "    0.\n"},
    {"removeWaitProc", (PyCFunction)sr_py_remove_wait, METH_VARARGS | METH_KEYWORDS,
     "removeWaitProc(backIds) -> int | None\n\n"
     "Remove pending tasks matching backIds from decode and proc queues only.\n"
     "Tasks already in encode or output queues are kept.\n"
     "Args:\n"
     "    backIds: Iterable of integer callback IDs to remove (e.g. list, tuple, set).\n"
     "Returns:\n"
     "    0 on success, or None if not initialized, invalid argument, or backIds is empty.\n"},
    {"load", (PyCFunction)sr_py_load, METH_VARARGS | METH_KEYWORDS,
     "load(block=0) -> tuple[bytes | None, str, int, float] | None\n\n"
     "[DEPRECATED] Retrieve a completed task from the output queue as a 4-tuple.\n"
     "Deprecated: Use load2() instead, which returns an extensible dict containing dimensions,\n"
     "bitDepth, stage timings, and per-task error details.\n"
     "Args:\n"
     "    block: 0 to block until a result is ready or stop() is called (default 0);\n"
     "        non-zero (e.g. 1) for non-blocking mode.\n"
     "Returns:\n"
     "    (data, format, backId, tick) where data is output image bytes (None on task error,\n"
     "    check getLastError()), format is output format string, backId is the callback ID,\n"
     "    and tick is total processing time in seconds; or None if not initialized, stopped,\n"
     "    or no result is ready in non-blocking mode.\n"},
    {"load2", (PyCFunction)sr_py_load2, METH_VARARGS | METH_KEYWORDS,
     "load2(block=0) -> dict | None\n\n"
     "Retrieve a completed task from the output queue as an extensible dict.\n"
     "Args:\n"
     "    block: 0 to block until a result is ready or stop() is called (default 0);\n"
     "        non-zero (e.g. 1) for non-blocking mode.\n"
     "Returns:\n"
     "    Dict with keys:\n"
     "        'data' (bytes | None): Output image bytes, or None on task error.\n"
     "        'format' (str): Output format string (empty string on task error).\n"
     "        'inFormat' (str): Detected input format string (empty string if decode failed).\n"
     "        'inWidth' (int): Input image width in pixels (0 if decode failed).\n"
     "        'inHeight' (int): Input image height in pixels (0 if decode failed).\n"
     "        'outWidth' (int): Output image width in pixels (0 on task error).\n"
     "        'outHeight' (int): Output image height in pixels (0 on task error).\n"
     "        'bitDepth' (int): Encoded output bit depth per channel (8, 12 for AVIF, or 16; 0 on task error).\n"
     "        'modelIndex' (int): Actual model index executed (resolved target for auto-route presets, else submitted index).\n"
     "        'requestedModelIndex' (int): Original model index passed to add()/process().\n"
     "        'isAnimated' (bool): True if input image has multiple frames (animated), else False.\n"
     "        'backId' (int): Callback ID passed to add().\n"
     "        'tick' (float): Total processing time in seconds.\n"
     "        'decodeTick' (float): Decode stage time in seconds.\n"
     "        'procTick' (float): Inference stage time in seconds.\n"
     "        'encodeTick' (float): Encode stage time in seconds.\n"
     "        'error' (str): Per-task error message (empty string on success).\n"
     "        'errorCode' (str): Structured error code ('ok', 'oom', 'device_lost', 'model_error', 'io_error', 'invalid_arg', 'unsupported', 'internal_error').\n"
     "    Or None if not initialized, sync-only mode, stopped, or no result is ready in non-blocking mode.\n"},
    {"getLastError", (PyCFunction)sr_py_get_error, METH_VARARGS,
     "getLastError() -> str\n\n"
     "Get the last error message recorded by sr_vulkan (preferring the current thread).\n"
     "Note: Only updated on failure and may retain a previous error after a subsequent\n"
     "successful call; consult only when an API call fails, and prefer per-task\n"
     "'errorCode'/'error' fields on result dicts.\n"
     "Returns:\n"
     "    Error message string (empty string if no error).\n"},
    {"stop", (PyCFunction)sr_py_stop, METH_VARARGS | METH_KEYWORDS,
     "stop(wait=False) -> int\n\n"
     "Clear all queues, signal worker threads to exit, release ncnn/Vulkan resources, and reset state.\n"
     "Args:\n"
     "    wait: If True, synchronously wait for all in-flight sync calls, worker threads, and GPU teardown\n"
     "        to finish before returning (default False).\n"
     "Returns:\n"
     "    0.\n"},
    {"getVersion", sr_py_version, METH_VARARGS,
     "getVersion() -> str\n\n"
     "Get the sr_vulkan library version string.\n"
     "Project: https://github.com/moecodelab/sr-ncnn-vulkan\n"},
    {"setDebug", sr_py_set_debug, METH_VARARGS,
     "setDebug(isDebug) -> int\n\n"
     "Enable or disable debug logging to stdout/stderr (positional argument only).\n"
     "Args:\n"
     "    isDebug: True/1 to enable debug logs, False/0 to disable (default False).\n"
     "Returns:\n"
     "    0 on success.\n"},
    {"setModelPath", sr_py_set_path, METH_VARARGS,
     "setModelPath(path=None) -> int\n\n"
     "Set the custom root directory for model files (positional argument only).\n"
     "Args:\n"
     "    path: Directory path containing model subdirectories (waifu2x, realcugan, realesrgan, realsr,\n"
     "        or custom modelDir). If omitted or None, uses the sr_vulkan package directory.\n"
     "Returns:\n"
     "    0 on success.\n"},
    {"getModelName", sr_py_get_model_name, METH_VARARGS,
     "getModelName(modelIndex) -> str | None\n\n"
     "Get the model name for a built-in or registered custom model index (positional argument only).\n"
     "Args:\n"
     "    modelIndex: Model index (supports both normal and TTA indices).\n"
     "Returns:\n"
     "    Model name string on success (with '_TTA' suffix for TTA indices), or None if modelIndex is invalid (check getLastError()).\n"},
    {"getModelList", sr_py_get_model_list, METH_NOARGS,
     "getModelList() -> list[dict]\n\n"
     "Return metadata dicts for all registered models (built-in and custom).\n"
     "Each dict contains: 'index', 'ttaIndex', 'name', 'modelDir', 'fileName',\n"
     "'engine', 'scale', 'noise', 'prepadding', 'isBuiltin', 'isAutoRoute', 'routeTargets'.\n"},
    {"registerModel", (PyCFunction)sr_py_register_model, METH_VARARGS | METH_KEYWORDS,
     "registerModel(modelName, modelDir, scale, prepadding=-1, engine='realesrgan', noise=-1, fileName='') -> int\n\n"
     "Register a super-resolution ncnn model (<fileName>.param and <fileName>.bin).\n"
     "Re-registering the same (modelName, modelDir) updates metadata and returns the existing index.\n"
     "Args:\n"
     "    modelName: Logical model name for registration and getModelName().\n"
     "    modelDir: Directory containing the model files (absolute path, subdirectory under\n"
     "        model path set by setModelPath()/default path, or '' for the base model directory).\n"
     "    scale: Native upscale ratio (1, 2, 3, or 4).\n"
     "    prepadding: Optional border prepadding in pixels (-1 = engine default, >= 0 = explicit).\n"
     "    engine: Optional SuperResolution engine ('realesrgan', 'waifu2x', 'realcugan', 'realsr';\n"
     "        default 'realesrgan', case-insensitive).\n"
     "    noise: Optional denoise level (default -1; used by waifu2x/realcugan).\n"
     "    fileName: Optional model filename without .param/.bin extension (default '' uses modelName).\n"
     "Returns:\n"
     "    Registered modelIndex (odd int >= 1; TTA index is modelIndex + 1), or -1 on error (check getLastError()).\n"},
    {"unregisterModel", (PyCFunction)sr_py_unregister_model, METH_VARARGS | METH_KEYWORDS,
     "unregisterModel(modelIndex) -> int\n\n"
     "Unregister a previously registered custom model and evict it from the shared model cache.\n"
     "Built-in models cannot be unregistered.\n"
     "Args:\n"
     "    modelIndex: Model index returned by registerModel() (normal or TTA index).\n"
     "Returns:\n"
     "    0 on success, or -1 if invalid or built-in (check getLastError()).\n"},
    {"registerHeifLibrary", (PyCFunction)sr_py_register_heif_library, METH_VARARGS,
     "registerHeifLibrary(path) -> bool\n\n"
     "Register and load an external libheif shared library (e.g. from sr-vulkan-plugin-heif)\n"
     "for runtime HEIF/HEIC decoding.\n"
     "Args:\n"
     "    path: Path to libheif shared library (heif.dll / libheif.so.1 / libheif.dylib).\n"
     "Returns:\n"
     "    True if loaded successfully, else False (check getLastError()).\n"},
    {"hasHeifPlugin", (PyCFunction)sr_py_has_heif_plugin, METH_NOARGS,
     "hasHeifPlugin() -> bool\n\n"
     "Return True if a compatible libheif shared library is loaded and ready for HEIF/HEIC decoding.\n"},
    {"getHeifVersion", (PyCFunction)sr_py_get_heif_version, METH_NOARGS,
     "getHeifVersion() -> str\n\n"
     "Return the loaded libheif version string, or '' if no HEIF plugin is loaded.\n"},
    {NULL, NULL, 0, NULL}        /* Sentinel */
};

extern PyType_Spec SrAnimDecoderSpec;

static int sr_vulkan_exec(PyObject *m) {
    PyObject* animDecoderType = PyType_FromSpec(&SrAnimDecoderSpec);
    if (!animDecoderType) {
        return -1;
    }
    if (PyModule_AddObject(m, "AnimDecoder", animDecoderType) < 0) {
        Py_DECREF(animDecoderType);
        return -1;
    }

    sr_init_builtin_models();
    std::vector<SrModelInfo> models = sr_get_model_list();
    char modelName[256];
    char modelNameTTa[256];
    for (size_t j = 0; j < models.size(); j++)
    {
        const SrModelInfo& info = models[j];
        if (!info.isBuiltin)
            continue;
        snprintf(modelName, sizeof(modelName), "MODEL_%s", info.name.c_str());
        snprintf(modelNameTTa, sizeof(modelNameTTa), "%s_TTA", modelName);
        if (PyModule_AddIntConstant(m, modelName, info.index) < 0) {
            return -1;
        }
        if (PyModule_AddIntConstant(m, modelNameTTa, info.index + 1) < 0) {
            return -1;
        }
    }
    Py_INCREF(Py_True);
    if (PyModule_AddObject(m, "HAS_SYNC_STOP", Py_True) < 0) {
        Py_DECREF(Py_True);
        return -1;
    }
#ifdef SR_ENABLE_AVIF_ENCODE
    Py_INCREF(Py_True);
    if (PyModule_AddObject(m, "HAS_AVIF_ENCODE", Py_True) < 0) {
        Py_DECREF(Py_True);
        return -1;
    }
#else
    Py_INCREF(Py_False);
    if (PyModule_AddObject(m, "HAS_AVIF_ENCODE", Py_False) < 0) {
        Py_DECREF(Py_False);
        return -1;
    }
#endif
    static std::once_flag atexit_flag;
    std::call_once(atexit_flag, []() {
        Py_AtExit(sr_py_atexit_handler);
    });
    return 0;
}

static struct PyModuleDef_Slot Slots[] = {
    {Py_mod_exec, (void*)sr_vulkan_exec},
#if !defined(Py_LIMITED_API) && defined(Py_mod_gil) && defined(Py_MOD_GIL_NOT_USED)
    // Python 3.13+ freethreading support (not supported under Py_LIMITED_API)
    {Py_mod_gil, (void*)Py_MOD_GIL_NOT_USED},
#endif
    {0, NULL}
};

static struct PyModuleDef sr_vulkan_module = {
    PyModuleDef_HEAD_INIT,
    "sr_vulkan",   /* name of module */
    "Super-resolution and image format conversion module powered by ncnn and Vulkan.", /* module documentation, may be NULL */
    0,       /* size of per-interpreter state of the module,
                 or -1 if the module keeps state in global variables. */
    SrMethods,
    Slots,
    NULL, NULL, NULL
};


static const char* Version = "3.3.0";
#endif 