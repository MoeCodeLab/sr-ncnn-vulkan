# sr-vulkan

[简体中文](./README.md) | English

A cross-platform Python C extension for image/video super-resolution and multi-format image conversion powered by [ncnn](https://github.com/Tencent/ncnn) (Vulkan GPU & CPU), integrating four engines:
- [waifu2x-ncnn-vulkan](https://github.com/nihui/waifu2x-ncnn-vulkan)
- [realcugan-ncnn-vulkan](https://github.com/nihui/realcugan-ncnn-vulkan)
- [realsr-ncnn-vulkan](https://github.com/nihui/realsr-ncnn-vulkan)
- [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)

### Features
- **Cross-platform**: Windows, Linux, macOS (Vulkan GPU acceleration & automatic CPU fallback)
- **Multi-format Image Codec**:
  - Supported Input Formats: JPG/JPEG, PNG, BMP, GIF, WebP, Animated WebP, APNG, JPEG XL (JXL)
  - Supported Output Formats: JPG/JPEG, PNG, BMP, WebP, Animated WebP, APNG, JPEG XL (JXL) *(GIF input defaults to WebP when `format=""`)*
- **16-bit Image Support & ICC Preservation**:
  - Supports 16-bit input and output for PNG / APNG / JXL; automatically converts to 8-bit when exporting to JPG / WebP / BMP
  - Preserves embedded RGB ICC profiles across PNG, APNG, JXL, JPEG, and WebP
- **Rich Model Support & Dynamic Registration**: Built-in presets across Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN, APISR, ClearReality, Ani4K v2, Nomos8k, AnimeJaNai / IllustrationJaNai / MangaJaNai, OpenModelDB models, and auto-routing presets (standard & TTA modes), plus runtime custom ncnn model registration via `registerModel()`
- **Flexible Execution Modes**:
  - **Synchronous SR**: `process()` for single-image calls; `processRaw()` for zero-codec raw RGB/RGBA pixel buffers
  - **Asynchronous Pipeline**: `add()` + `load2()` multi-threaded queues for high-throughput batch workloads
  - **Video Super-Resolution**: `upscale_video()` via dual FFmpeg raw pipes, supporting 8-bit and 10-bit SDR/HDR video with lossless audio/subtitle stream copy
  - **Standalone Format Conversion**: `convert()` converts and resizes images synchronously without initializing Vulkan or loading models

---

## Execution Flowcharts

### 1. Asynchronous Image Pipeline (`add` → `load` / `load2`)

Best for concurrent batch throughput; decode, inference, and encode run in parallel across dedicated worker thread pools:

```text
[Python] Input image bytes ──► sr.add(...)
═══════════════════════ Enter C++ (GIL released, background worker pools) ════════════════════════
  │
  ▼
[C++] [Todecode Queue] ──► [Decode Pool] (to_load: format probe / EXIF orient / 8·16-bit / ICC)
                               │
                               ▼
[C++] [Toproc Queue]   ──► [Proc Pool] (auto height/gray routing / SharedModels LRU / Vulkan·CPU SR)
                               │
                               ▼
[C++] [Toencode Queue] ──► [Encode Pool] (stbir 8·16-bit resize / 8-bit downcast / to_save + ICC)
                               │
                               ▼
[C++] [Tosave Queue] ──────────┘
═══════════════════════ Return to Python ═════════════════════════════════════════════════════════
  │
  ▼
[Python] sr.load2() returns output bytes, dimensions, bit depth & stage timings (sr.load() is deprecated)
```

### 2. Synchronous Image & Raw Pixel SR (`process` / `processRaw`)

Bypasses async queues, releases the GIL on the calling thread, and returns a `load2()`-compatible dict directly:

```text
[Synchronous Image SR: sr.process]
[Python] Input image bytes ──► sr.process(...)
─────────────────────── Enter C++ (GIL released on caller thread, no async queue) ────────────────
  ▼
[C++] to_load (decode / EXIF / 8·16-bit / ICC)
  ▼
[C++] SharedModels inference (Vulkan / CPU)
  ▼
[C++] stbir resize + to_save (encode + ICC writeback)
─────────────────────── Return to Python ─────────────────────────────────────────────────────────
  ▼
[Python] Returns LoadResult dict (data / format / outWidth / outHeight / bitDepth / tick, ...)


[Synchronous Raw Pixel SR: sr.processRaw]
[Python] Raw RGB / RGBA buffer (bytes / bytearray / memoryview, 8-bit or 16-bit) ──► sr.processRaw(...)
─────────────────────── Enter C++ (GIL released on caller thread, zero image codec) ──────────────
  ▼
[C++] Wrap directly as ncnn::Mat (uint8 fast path for 8-bit, float path for 16-bit)
  ▼
[C++] SharedModels inference (Vulkan / CPU) ──► stbir resize (to exact outWidth × outHeight)
─────────────────────── Return to Python ─────────────────────────────────────────────────────────
  ▼
[Python] Returns RawProcessResult dict (raw RGB/RGBA bytes + channels / bitDepth)
```

### 3. Synchronous Video Super-Resolution (`upscale_video`, 8-bit & 10-bit)

Streams raw frames directly through FFmpeg pipes with zero temporary frame files on disk. Decoder and encoder run in separate FFmpeg child processes buffered by OS pipes, while the main loop processes one frame at a time with constant memory footprint:

```text
[Python] Input video ──► probe_video() ──► [Subprocess ffprobe] (size / rotation / fps / bit depth / HDR tags)
  │
  ├─► [Subprocess ffmpeg decoder] (-r fps -f rawvideo -pix_fmt rgb24 or rgb48le pipe:1)
  │        │  OS pipe buffer
  │        ▼
  │   [Python loop] Reads 1 exact raw frame (8-bit: W×H×3 bytes, 10-bit+: W×H×6 bytes; constant memory)
  │        │  calls sr.processRaw(...)
  │        ▼
  │   ┌──── C++ (GIL released, Vulkan / CPU inference) ───────────────────────────────────────────┐
  │   │  Wrap raw pixels as ncnn::Mat ──► SharedModels SR (10-bit+ uses 16-bit float) ──► resize  │
  │   └───────────────────────────────────────────────────────────────────────────────────────────┘
  │        │  returns upscaled raw frame bytes
  │        ▼
  │   [Python loop] Writes strictly in-order frame to encoder pipe + progress_callback (False cancels)
  │        │  OS pipe buffer
  │        ▼
  └─► [Subprocess ffmpeg encoder] (-f rawvideo -pix_fmt rgb24/rgb48le -s outW×outH -r fps -i pipe:0 -i input)
           │  Encodes video (default: libx264/yuv420p for 8-bit, libx265/yuv420p10le for 10-bit+, NVENC supported)
           │  Preserves color/HDR metadata; copies audio & subtitle streams losslessly (-c:a copy -c:s copy)
           ▼
       Output video
```

---

## Install

```shell
pip install sr-vulkan -v
```

---

## Download Models & `setModelPath`

Super-resolution models are distributed separately. Download the models from the dedicated model repository:

- **Models Repository**: https://github.com/moecodelab/sr-ncnn-vulkan-models

Place the downloaded models under a local directory (e.g. `./models`) and point `sr_vulkan` to the model root directory using `sr.setModelPath(...)` before calling `sr.initSet(...)`:

```python
sr.setModelPath("/path/to/models")
```

Expected directory structure under the model root directory:

```text
models/
├── waifu2x/
├── realcugan/
├── realesrgan/
├── realsr/
├── apisr/
├── ani4k/
├── ClearReality/
├── janai/
├── NMKD/
├── nomos/
└── other/
```

- Call `sr.getModelList()` at runtime to inspect all built-in and custom registered models along with their indices, directories, filenames, engines, and scales.
- If `setModelPath()` is not called (and `initSet(..., noDefaultPath=0)`), `sr_vulkan` falls back to its package installation directory (for compatibility with legacy `sr-vulkan-model-*` packages).

---

## Quick Start

### 0. One-Line File Upscaling (`upscale_image`, pass input & output paths directly)

The fastest way to get started: automatically initializes GPU/CPU, infers output format from the file extension (`.jpg`/`.png`/`.webp`/`.bmp`/`.apng`/`.jxl`), and defaults to the model's native scale:

```python
from sr_vulkan import upscale_image

res = upscale_image("input.jpg", "output.png", model_path="/path/to/models")
print(res)
# Or customize model / scale / exact dimensions:
# upscale_image("in.png", "out.jxl", model_index=sr.MODEL_REALCUGAN_PRO_UP2X, scale=2.0)
# upscale_image("in.jpg", "out.webp", width=1920, height=1080)
```

> If `sr.init()` / `sr.setModelPath()` / `sr.initSet()` were already called, `upscale_image()` reuses the active device and loaded model cache with zero re-initialization overhead.

---

### 1. Synchronous Single-Image Super-Resolution (`process`)

```python
import time
from sr_vulkan import sr_vulkan as sr

# 1. Initialize ncnn / Vulkan and set model root directory
sts = sr.init()
gpu_list = sr.getGpuInfo()
sr.setModelPath("/path/to/models")

# 2. Select compute device (gpuId >= 0 for Vulkan GPU, or -1 for CPU fallback)
if sts < 0 or not gpu_list:
    sts = sr.initSet(gpuId=-1, cpuNum=sr.getCpuCoreNum())
else:
    sts = sr.initSet(gpuId=0)
assert sts == 0, sr.getLastError()

# 3. Run synchronous super-resolution (preserves 16-bit for PNG/APNG/JXL)
with open("test/0.jpg", "rb") as f:
    img_data = f.read()

# Scale by ratio:
res = sr.process(
    data=img_data,
    modelIndex=sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X,
    scale=2.0,
    format="png",  # "" keeps input format; supported: "", "jpg", "jpeg", "png", "bmp", "webp", "apng", "jxl"
)
# Or resize to exact output dimensions:
# res = sr.process(img_data, sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X, width=1000, height=1000, format="webp", tileSize=200)

if res and res["data"]:
    with open(f"output.{res['format']}", "wb") as f:
        f.write(res["data"])
    print(
        f"Saved output.{res['format']} | "
        f"{res['inFormat']} {res['inWidth']}x{res['inHeight']} -> "
        f"{res['format']} {res['outWidth']}x{res['outHeight']} | "
        f"{res['bitDepth']}bit | tick={res['tick']:.3f}s"
    )
else:
    print("Task failed:", res["error"] if res else sr.getLastError())

# 4. Release resources (stop() shuts down worker threads asynchronously)
sr.stop()
time.sleep(1)
```

---

### 2. Asynchronous Batch Super-Resolution (`add` + `load2`)

```python
import time
from sr_vulkan import sr_vulkan as sr

sr.setDebug(True)
sts = sr.init()
gpu_list = sr.getGpuInfo()
sr.setModelPath("/path/to/models")

# Configure worker thread counts (decode, proc, encode) before initSet()
sr.setThreadNum(2, 2, 2)

sts = sr.initSet(gpuId=-1, cpuNum=sr.getCpuCoreNum()) if (sts < 0 or not gpu_list) else sr.initSet(gpuId=0)
assert sts == 0, sr.getLastError()

with open("test/0.jpg", "rb") as f:
    img_data = f.read()

task_id = sr.add(
    data=img_data,
    modelIndex=sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X,
    backId=1,
    scale=2.0,
    format="png",
)
assert task_id > 0, sr.getLastError()

# load2() returns a structured dict (legacy load() is deprecated)
res = sr.load2(0)
if res and res["data"]:
    with open(f"output_{res['backId']}.{res['format']}", "wb") as f:
        f.write(res["data"])
else:
    print("Task failed:", res["error"] if res else sr.getLastError())

sr.stop()
time.sleep(1)
```

---

### 3. Raw Pixel Super-Resolution (`processRaw`)

Pass interleaved RGB/RGBA pixel buffers (`bytes` / `bytearray` / `memoryview` / NumPy buffer) directly without image codec overhead, supporting 8-bit (`uint8`) and 16-bit (native-endian `uint16`):

```python
# raw_rgb16: width * height * 3 * 2 bytes of 16-bit interleaved RGB pixels
res = sr.processRaw(
    data=raw_rgb16,
    width=1920,
    height=1080,
    channels=3,
    modelIndex=sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X,
    outWidth=3840,
    outHeight=2160,
    bitDepth=16,   # 8 or 16 (default 8)
    tileSize=0,
)
if res and res["data"]:
    out_raw_bytes = res["data"]  # len = outWidth * outHeight * channels * (bitDepth // 8)
```

---

### 4. Video Super-Resolution (`upscale_video`, 8-bit & 10-bit)

Requires an external `ffmpeg` executable (download from https://www.ffmpeg.org/ , preferably with `ffprobe` in the same directory) and initialized `sr.init()` + `sr.initSet()`:

```python
import time
from sr_vulkan import VideoTaskController, sr_vulkan as sr, upscale_video

sr.init()
sr.setModelPath("/path/to/models")
assert sr.initSet(gpuId=0) == 0, sr.getLastError()

# Thread-safe controller: call ctrl.pause() / ctrl.resume() / ctrl.cancel() from a GUI/control thread
ctrl = VideoTaskController()

try:
    res = upscale_video(
        ffmpeg_path="ffmpeg",           # or full path, e.g. r"C:\ffmpeg\bin\ffmpeg.exe"
        input_path="input.mkv",
        output_path="output_4k.mkv",
        model_index=sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X,
        scale=2.0,                      # defaults to model native scale if omitted; also supports width/height
        bit_depth="auto",               # "auto": rgb24 for 8-bit sources, rgb48le (16-bit) for 10-bit+ sources
        # vcodec="hevc_nvenc",          # optional hardware encoder (auto-selects p010le for 10-bit)
        crf=18,
        preset="medium",
        copy_audio=True,                # stream-copy audio tracks losslessly
        copy_subtitles=True,            # stream-copy subtitle tracks
        hdr_mode="auto",                # "auto"/"passthrough" preserves color/HDR tags; "sdr" tone-maps HDR to BT.709
        controller=ctrl,                # pause/resume/cancel safely (paused time excluded from avgFps & ETA)
        status_callback=lambda ev: (    # structured VideoProgress dict (stage/percent/fps/eta); return False to cancel
            print(f"\r[{ev['stage']}] {ev['percent']:.1f}% ({ev['fps']:.2f} fps)", end="", flush=True)
        ),
        callback_interval=0.1,          # minimum seconds between running callbacks (prevents UI flooding)
        cleanup_on_cancel=True,         # automatically remove incomplete output file on cancel
    )
    print("\nDone:", res)
finally:
    sr.stop()
    time.sleep(1)
```

---

## Register Custom Models (`registerModel`)

Dynamically register third-party ncnn super-resolution models (`.param` and `.bin` pairs) at runtime using `sr.registerModel()`:

```python
sr.registerModel(
    modelName: str,
    modelDir: str,
    scale: int,
    prepadding: int = -1,
    engine: str = "realesrgan",
    noise: int = -1,
    fileName: str = "",
) -> int
```

### Parameters

| Parameter | Type | Default | Description |
| :--- | :--- | :--- | :--- |
| `modelName` | `str` | *(required)* | Logical name for the model (also returned by `getModelName()`). |
| `modelDir` | `str` | *(required)* | Directory containing `<fileName>.param` and `<fileName>.bin`. Supports a subdirectory relative to `setModelPath()`, `""` for the root model directory, or an absolute path. |
| `scale` | `int` | *(required)* | Native upscale ratio of the model (`1`, `2`, `3`, or `4`). |
| `prepadding` | `int` | `-1` | Border prepadding in pixels (`-1` = engine default, `>= 0` = explicit value, e.g. `10`). |
| `engine` | `str` | `"realesrgan"` | Inference engine: `"realesrgan"`, `"waifu2x"`, `"realcugan"`, or `"realsr"` (case-insensitive). |
| `noise` | `int` | `-1` | Denoise level (used by `"waifu2x"` / `"realcugan"`). |
| `fileName` | `str` | `""` | Base filename without `.param`/`.bin` extension. If `""` or `None`, defaults to `modelName`. |

### Return Value & Behavior
- Returns a registered odd `modelIndex >= 1` for standard mode, or `-1` on error (check `sr.getLastError()`).
- **TTA Mode**: Use `modelIndex + 1` to run the same registered model with Test-Time Augmentation.
- **Idempotent Re-registration**: Calling `registerModel()` again with the same `(modelName, modelDir)` updates its metadata if changed and returns the existing `modelIndex`.
- **CPU vs. GPU**: Models using `"realesrgan"` require a Vulkan GPU (`gpuId >= 0`); `"waifu2x"`, `"realcugan"`, and `"realsr"` support both Vulkan GPU and CPU (`gpuId = -1`).

### Example

```python
import time
from sr_vulkan import sr_vulkan as sr

sr.init()
sr.setModelPath("/path/to/models")
assert sr.initSet(gpuId=0) == 0, sr.getLastError()

# Register <models>/custom/4xNomos8k_span_otf_medium_fp16.{param,bin}
model_index = sr.registerModel(
    modelName="4xNomos8k_span_otf_medium_fp16",
    modelDir="custom",
    scale=4,
    prepadding=10,
    engine="realesrgan",
)
assert model_index > 0, sr.getLastError()

use_index = model_index  # or model_index + 1 for TTA
with open("test/0.jpg", "rb") as f:
    img_data = f.read()

res = sr.process(img_data, use_index, scale=4.0, format="png")
if res and res["data"]:
    with open(f"custom_out.{res['format']}", "wb") as f:
        f.write(res["data"])

sr.stop()
time.sleep(1)
```

---

## Synchronous Format Conversion & Resize (`convert`)

`sr.convert()` converts image formats and optionally resizes images synchronously without calling `init()` or `initSet()`, preserving 16-bit depth (e.g. 16-bit PNG ↔ 16-bit JXL) and RGB ICC profiles, and returns a `load2()` / `process()`-compatible result dict:

```python
from sr_vulkan import sr_vulkan as sr

with open("test/0.jpg", "rb") as f:
    img_data = f.read()

sr.setWebpQuality(85)
sr.setAutoTransform(True)

# Format conversion (keep original resolution)
res = sr.convert(img_data, "webp")
if res and res["data"]:
    webp_bytes = res["data"]

# Format conversion + resize (both width > 0 and height > 0 required to resize)
resized_res = sr.convert(img_data, "jxl", width=320, height=240)
if resized_res and resized_res["data"]:
    resized_bytes = resized_res["data"]
```

---

## Key API Reference

For full type annotations, docstrings, and built-in `MODEL_*` constants, see [sr_vulkan/sr_vulkan.pyi](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/sr_vulkan/sr_vulkan.pyi).

| Category | Functions |
| :--- | :--- |
| **Lifecycle & Device** | `init()`, `getGpuInfo()`, `getGpuCoreNum(gpuId=0)`, `getCpuCoreNum()`, `setThreadNum(decodeNum, procNum, encodeNum)`, `initSet(gpuId, cpuNum=0, noDefaultPath=0)`, `stop()` |
| **Models** | `setModelPath(path=None)`, `registerModel(modelName, modelDir, scale, prepadding=-1, engine="realesrgan", noise=-1, fileName="")`, `getModelName(modelIndex)`, `getModelList()` |
| **Configuration** | `setDebug(isDebug)`, `setWebpQuality(quality)`, `setAutoTransform(flag)`, `setRealcuganSyncgap(syncgap)`, `setModelCacheSize(size)`, `getModelCacheSize()` |
| **Synchronous SR & Convert** | `process(...)`, `processRaw(...)`, `convert(data, format="", width=0, height=0)` |
| **Async Task Queue** | `add(...)`, `load2(block=0)`, `load(block=0)` *(deprecated)*, `remove(backIds)`, `removeWaitProc(backIds)`, `clear()` |
| **High-Level File & Video Helpers** | `upscale_image(input_path, output_path, ...)`, `upscale_video(ffmpeg_path, input_path, output_path, ...)`, `VideoTaskController`, `probe_video(ffmpeg_path, input_path, ffprobe_path=None)` |
| **Diagnostics** | `getLastError()`, `getVersion()` |

---

## Examples & Tests

- **Demos**: See [test/](https://github.com/moecodelab/sr-ncnn-vulkan/tree/main/test) for complete examples:
  - [test/demo_sync_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_sync_sr.py) — Synchronous single-image super-resolution (`init` → `setModelPath` → `initSet` → `process` → `stop`)
  - [test/demo_threading_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_threading_sr.py) — Asynchronous multi-threaded batch super-resolution (`add` / `load2`)
  - [test/demo_custom_model.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_custom_model.py) — Custom model registration (`registerModel` + `process`)
  - [test/demo_convert_fmt.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_convert_fmt.py) — Synchronous format conversion & resizing (`convert`)
  - [test/demo_video_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_video_sr.py) — Synchronous video super-resolution (`upscale_video`, 8-bit & 10-bit)
- **Integration Tests**: See [test/integration/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/integration/README.md)

---

## Build from Source

```shell
pip install wheel
python setup.py bdist_wheel
```

Platform helper scripts are also provided:
- Windows: `build.ps1`
- Linux: `build.sh`
- macOS: `build_mac.sh`
