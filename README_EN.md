# sr-vulkan

[简体中文](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/README.md) | English

A cross-platform Python C extension for image/video super-resolution and multi-format image conversion powered by [ncnn](https://github.com/Tencent/ncnn) (Vulkan GPU & CPU), integrating four engines:
- [waifu2x-ncnn-vulkan](https://github.com/nihui/waifu2x-ncnn-vulkan)
- [realcugan-ncnn-vulkan](https://github.com/nihui/realcugan-ncnn-vulkan)
- [realsr-ncnn-vulkan](https://github.com/nihui/realsr-ncnn-vulkan)
- [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)

### Features
- **Cross-platform**: Windows, Linux, macOS (Vulkan GPU acceleration & automatic CPU fallback; pure-CPU codec APIs work even without a GPU or Vulkan runtime)
- **Multi-format Image Codec**:
  - **Decode & Encode**: JPG/JPEG, PNG, BMP, GIF (static/animated), WebP (static/animated), APNG, JPEG XL (JXL, static/animated), AVIF (static/animated; encoding requires `sr.HAS_AVIF_ENCODE`), **TIFF (`.tif`/`.tiff`)**, **JPEG 2000 (`.jp2`/`.j2k`)**, **ICO** (≤256×256 PNG-in-ICO), and **TGA**
  - **Decode Only**: **CUR**, **PNM (`P1`–`P6`)**, **PSD** (RGB composite layer), plus **HEIF / HEIC** via the optional runtime plugin [sr-vulkan-plugin-heif](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif)
  - Ships with visually lossless sweet-spot default qualities (WebP `80` / JPEG `85` / AVIF `75` / JXL `90` / GIF `90`) plus per-call `quality` override
- **High Bit-Depth & Color Management**:
  - Supports 16-bit input/output for PNG / APNG / JXL / TIFF / JP2 / J2K, 16-bit PNM input, 8/10/12-bit AVIF input (8/12-bit AVIF output), and 8/10/12-bit HEIF plugin input; automatically downcasts to 8-bit when exporting to JPG / WebP / BMP / ICO / TGA
  - Preserves/extracts embedded RGB ICC profiles across PNG, APNG, JXL, JPEG, WebP, AVIF, TIFF, JP2, and HEIF; raw pixel decoders (`decodeRaw` / `AnimDecoder`) automatically convert wide-gamut ICC (e.g. Display P3) to sRGB
- **Rich Model Support & Dynamic Registration**: Built-in presets across Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN, APISR, ClearReality, Ani4K v2, Nomos8k, AnimeJaNai / IllustrationJaNai / MangaJaNai, OpenModelDB models, and auto-routing presets (standard & TTA modes), plus runtime custom ncnn model registration via `registerModel()`
- **Flexible Execution Modes**:
  - **Synchronous SR**: `process()` for single-image calls; `processRaw()` for zero-codec raw RGB/RGBA pixel buffers
  - **Asynchronous Pipeline**: `add()` + `load2()` multi-threaded queues for high-throughput batch workloads
  - **Video Super-Resolution**: `upscale_video()` via dual FFmpeg raw pipes, supporting 8-bit and 10-bit SDR/HDR video; losslessly stream-copies audio, stream-copies subtitles for containers like MKV, and transcodes text subtitles to `mov_text` for MP4/MOV/M4V outputs (incompatible bitmap subtitles such as PGS/VobSub will fail muxing unless `copy_subtitles=False`)
  - **Standalone Pure-CPU Codec**: Without calling `init()` / `initSet()`, use `probe()` for header inspection, `decodeRaw()` for raw pixels (including `bgra` for Qt `QImage`), `AnimDecoder` for streaming frame-by-frame animation playback, `convert()` for format conversion & resizing, and `convertSlices()` for GIL-free image slice rearrangement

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

The fastest way to get started: automatically initializes GPU/CPU, infers output format from the file extension (`.jpg`/`.png`/`.webp`/`.bmp`/`.gif`/`.apng`/`.jxl`/`.avif`), and defaults to the model's native scale:

```python
from sr_vulkan import upscale_image

res = upscale_image("input.jpg", "output.png", model_path="/path/to/models")
print(res)
# Or customize model / scale / exact dimensions / quality:
# upscale_image("in.png", "out.jxl", model_index=sr.MODEL_REALCUGAN_PRO_UP2X, scale=2.0, quality=90)
# upscale_image("in.jpg", "out.webp", width=1920, height=1080, quality=85)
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
    format="png",  # "" keeps input format; supported: "", "jpg", "jpeg", "png", "bmp", "gif", "webp", "apng", "jxl", "avif"
    quality=None,  # optional 1..100 per-call output quality override (does not mutate global defaults)
)
# Or resize to exact output dimensions:
# res = sr.process(img_data, sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X, width=1000, height=1000, format="webp", tileSize=200, quality=85)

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

# 4. Release resources (wait=True blocks until worker threads and GPU state are released)
sr.stop(wait=True)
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

sr.stop(wait=True)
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
from sr_vulkan import sr_vulkan as sr, upscale_video

sr.init()
sr.setModelPath("/path/to/models")
assert sr.initSet(gpuId=0) == 0, sr.getLastError()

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
        progress_callback=lambda done, total, fps: (
            print(f"\rProgress: {done}/{total or '?'} ({fps:.2f} fps)", end="", flush=True)
        ),
    )
    print("\nDone:", res)
finally:
    sr.stop(wait=True)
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
- **Device Support**: All four engines (`"realesrgan"`, `"waifu2x"`, `"realcugan"`, and `"realsr"`) support both Vulkan GPU (`gpuId >= 0`) and CPU (`gpuId = -1`).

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

sr.stop(wait=True)
```

---

## Standalone Pure-CPU Codec (`probe` / `decodeRaw` / `AnimDecoder` / `convert` / `convertSlices`)

All APIs below run **without calling `init()` or `initSet()`** (no GPU or Vulkan required), release the GIL throughout C++ execution, and use conservative resolution-adaptive multithreading for large images while keeping small images single-threaded.

### 1. Header Probe & Raw Pixel Decode (`probe` / `decodeRaw`)

```python
from sr_vulkan import sr_vulkan as sr

with open("test/0.jpg", "rb") as f:
    img_data = f.read()

# Zero-pixel header inspection: format, dimensions, frameCount, loopCount, alpha & bitDepth
info = sr.probe(img_data)
print(info["format"], info["width"], info["height"], info["isAnimated"], info["loopCount"])

# Decode to tightly packed 8-bit raw pixels (rgb / rgba / bgra / auto / auto_bgra)
# Animated inputs decode frame 0 only; JPEG/WebP use fast native scaling; wide-gamut ICC (e.g. Display P3) converts to sRGB
raw = sr.decodeRaw(img_data, maxEdge=1024, pixelFormat="bgra")
if raw["errorCode"] == "ok":
    pixels = raw["data"]  # Ready for Qt QImage.Format_ARGB32 (bytesPerLine = width * 4)
```

### 2. Streaming Animation Decoder (`AnimDecoder`)

Supports GIF / WebP / APNG / JXL / AVIF animations and static images with O(1) frame memory, ideal for UI playback:

```python
with sr.AnimDecoder(anim_bytes, maxEdge=1080, pixelFormat="bgra") as dec:
    if dec.isValid:
        print(dec.format, dec.width, dec.height, dec.frameCount, dec.loopCount)
        while True:
            frame = dec.nextFrame()
            if frame is None:
                break
            # frame contains data / width / height / channels / pixelFormat / durationMs / frameIndex
        dec.reset()  # Rewind to frame 0 for looping playback
```

### 3. Synchronous Format Conversion & Resize (`convert`)

Preserves high bit depth (e.g. 16-bit PNG ↔ 16-bit JXL / TIFF / JP2 / 12-bit AVIF), static/animated GIF encoding, and RGB ICC profiles, returning a `load2()` / `process()`-compatible dict. All encoding APIs accept an optional per-call `quality` (`1..100`) overriding global defaults (WebP `80` / JPEG `85` / AVIF `75` / JXL `90` / GIF `90`):

```python
sr.setWebpQuality(85)
sr.setAutoTransform(True)

# Format conversion (keep original resolution; supports webp / jxl / avif / png / jpg / gif / apng / bmp / tiff / jp2 / j2k / ico / tga)
res = sr.convert(img_data, "webp")
if res and res["data"]:
    webp_bytes = res["data"]

# Format conversion + resize + per-call quality (100 = lossless for WebP/AVIF/JXL)
resized_res = sr.convert(img_data, "jxl", width=320, height=240, quality=90)
if resized_res and resized_res["data"]:
    resized_bytes = resized_res["data"]
```

### 4. GIL-Free Image Slice Rearrangement (`convertSlices`)

Splits an image into `N` strips along `axis="y"` (vertical, default) or `axis="x"` (horizontal), with the last slice absorbing `dim % N`, and reassembles them in the requested 0-based order entirely in C++ with the GIL released:

```python
# 1. Integer N shorthand: reverse vertical order [N-1, ..., 1, 0]
res = sr.convertSlices(img_data, 10, quality=80)

# 2. Custom 0-based permutation (slices[i] is the source slice placed at output index i)
res2 = sr.convertSlices(img_data, [0, 2, 1], format="jpg", axis="x", quality=85)
if res and res["errorCode"] == "ok":
    out_bytes = res["data"]
```

### 5. Supported Formats & Optional HEIF/HEIC Plugin

| Format | Decode (`probe` / `decodeRaw` / Input) | Encode (`convert` / `add` / `process`) | Bit Depth & Notes |
| :--- | :---: | :---: | :--- |
| `jpg` / `jpeg` | ✅ | ✅ | 8-bit, EXIF orientation, ICC & fast DCT downscaling |
| `png` / `apng` | ✅ (animated) | ✅ (animated) | 8/16-bit, EXIF & ICC |
| `webp` | ✅ (animated) | ✅ (animated) | 8-bit, EXIF, ICC & native scaling |
| `gif` | ✅ (animated) | ✅ (animated) | 8-bit, built-in palette quantization encoder |
| `jxl` | ✅ (animated) | ✅ (animated) | 8/16-bit, EXIF, ICC, lossy & lossless |
| `avif` | ✅ (animated) | ✅ (animated, `HAS_AVIF_ENCODE`) | 8/10/12-bit input, 8/12-bit output |
| `tiff` / `tif` | ✅ | ✅ | 8/16-bit, all 8 EXIF orientations, ICC & lossless Deflate write |
| `jp2` / `j2k` | ✅ | ✅ | 8/16-bit, JP2 container & raw J2K codestream, sYCC & ICC |
| `bmp` | ✅ | ✅ | 8-bit |
| `ico` / `cur` | ✅ | `ico` ✅ / `cur` ❌ | Picks largest entry (PNG & DIB+AND mask); `ico` write ≤256×256, `cur` defaults to `png` |
| `tga` | ✅ | ✅ | 8-bit (uncompressed & RLE decode; 24/32-bit write) |
| `pnm` (`pbm`/`pgm`/`ppm`) | ✅ | ❌ | `P1`–`P6` (8/16-bit) decode; defaults to `png` on save |
| `psd` | ✅ | ❌ | 8/16-bit RGB composite layer decode; defaults to `png` on save |
| `heic` / `heif` | 🔌 Plugin | ❌ | Enabled automatically via [sr-vulkan-plugin-heif](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) (8/10/12-bit + ICC); defaults to `png` on save |

The core `sr-vulkan` package remains **100% MIT-licensed** with zero bundled HEVC codec binaries. Installing the optional `sr-vulkan-plugin-heif` package enables automatic discovery on `import sr_vulkan` (you can also point to a system `libheif` shared library via `SR_VULKAN_HEIF_LIB` or `sr.registerHeifLibrary(path)`):

```python
import sr_vulkan as sr

print("HEIF plugin:", sr.hasHeifPlugin(), sr.getHeifVersion())
# Once sr-vulkan-plugin-heif is installed, probe / decodeRaw / convert / process / AnimDecoder support .heic/.heif seamlessly.
```

---

## Key API Reference

For full type annotations, docstrings, and built-in `MODEL_*` constants, see [sr_vulkan/sr_vulkan.pyi](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/sr_vulkan/sr_vulkan.pyi).

| Category | Functions / Constants |
| :--- | :--- |
| **Lifecycle & Device** | `init()`, `getGpuInfo()`, `getGpuCoreNum(gpuId=0)`, `getCpuCoreNum()`, `setThreadNum(decodeNum, procNum, encodeNum)`, `initSet(gpuId, cpuNum=0, noDefaultPath=0)`, `stop(wait=False)` |
| **Models** | `setModelPath(path=None)`, `registerModel(...)`, `unregisterModel(modelIndex)`, `getModelName(modelIndex)`, `getModelList()` |
| **Configuration** | `setDebug(isDebug)`, `setWebpQuality(quality)` *(default 80)*, `setAvifQuality(quality)` *(default 75)*, `setAvifSpeed(speed)` *(default 6)*, `setJpegQuality(quality)` *(default 85)*, `setJxlQuality(quality)` *(default 90)*, `setGifQuality(quality)` *(default 90)*, `setAutoTransform(flag)`, `setMaxDecodePixels(maxPixels)`, `setRealcuganSyncgap(syncgap)`, `setModelCacheSize(size)`, `getModelCacheSize()` |
| **Standalone Codec** | `probe(data, autoTransform=None)`, `decodeRaw(data, maxEdge=0, autoTransform=None, maxWidth=0, maxHeight=0, pixelFormat="auto", bitDepth=8)`, `AnimDecoder(...)`, `convert(data, format="", width=0, height=0, autoTransform=None, quality=None)`, `convertSlices(data, slices, format="", width=0, height=0, autoTransform=False, axis="y", quality=None)` |
| **HEIF Runtime Plugin** | `registerHeifLibrary(path)`, `hasHeifPlugin()`, `getHeifVersion()` |
| **Synchronous SR** | `process(...)`, `processRaw(...)` |
| **Async Task Queue** | `add(...)`, `load2(block=0)`, `load(block=0)` *(deprecated)*, `remove(backIds)`, `removeWaitProc(backIds)`, `clear()` |
| **High-Level File & Video Helpers** | `upscale_image(input_path, output_path, ...)`, `upscale_video(ffmpeg_path, input_path, output_path, ...)`, `probe_video(ffmpeg_path, input_path, ffprobe_path=None)` |
| **Diagnostics & Capabilities** | `getLastError()`, `getVersion()`, `HAS_AVIF_ENCODE`, `HAS_SYNC_STOP` |

---

## Examples & Tests

- **Demos**: See [test/](https://github.com/moecodelab/sr-ncnn-vulkan/tree/main/test) for complete examples:
  - [test/demo_sync_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_sync_sr.py) — Synchronous single-image super-resolution (`init` → `setModelPath` → `initSet` → `process` → `stop`)
  - [test/demo_threading_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_threading_sr.py) — Asynchronous multi-threaded batch super-resolution (`add` / `load2`)
  - [test/demo_custom_model.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_custom_model.py) — Custom model registration (`registerModel` + `process`)
  - [test/demo_convert_fmt.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_convert_fmt.py) — Synchronous format conversion, resizing, slice rearrangement & per-call quality (`convert` / `convertSlices`)
  - [test/demo_video_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_video_sr.py) — Synchronous video super-resolution (`upscale_video`, 8-bit & 10-bit)
- **Integration Tests**: See [test/integration/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/integration/README.md)

---

## Build from Source

Initialize all submodules first (`ncnn`, `libwebp`, `libjpeg-turbo`, `zlib-ng`, `libjxl`, `libavif`, `aom`, `libtiff`, `openjpeg`). Building bundled `libaom` (AVIF support) requires `perl` (plus `nasm` or `yasm` on x86/x64). CMake enables AVIF encoding by default (`-DSR_ENABLE_AVIF_ENCODE=ON`; pass `OFF` for decode-only builds).

```shell
git submodule update --init --recursive
pip install wheel
python setup.py bdist_wheel
```

Platform helper scripts are also provided (all default to building and packaging a `cp38-abi3` wheel into `dist/`):
- Windows: `build.ps1`
- Linux (`x86_64` / `aarch64`, defaults to `clang`/`clang++`): `build_linux.sh`
- macOS (Universal2): `build_mac.sh`
- Android (`arm64-v8a`, etc.): `build_android.ps1` (Windows host) / `build_android.sh` (Linux / WSL / macOS host)
