# sr-vulkan

A cross-platform Python C extension for image super-resolution and multi-format image conversion powered by [ncnn](https://github.com/Tencent/ncnn) (Vulkan GPU & CPU), integrating:
- [waifu2x-ncnn-vulkan](https://github.com/nihui/waifu2x-ncnn-vulkan)
- [realcugan-ncnn-vulkan](https://github.com/nihui/realcugan-ncnn-vulkan)
- [realsr-ncnn-vulkan](https://github.com/nihui/realsr-ncnn-vulkan)
- [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)

### Features
- **Cross-platform**: Windows, Linux, macOS (Vulkan GPU & CPU fallback)
- **Supported Input Formats**: JPG/JPEG, PNG, BMP, GIF, WebP, Animated WebP, APNG, JPEG XL (JXL)
- **Supported Output Formats**: JPG/JPEG, PNG, BMP, WebP, Animated WebP, APNG, JPEG XL (JXL) *(GIF input defaults to WebP when `format=""`)*
- **Rich Model Support**: Built-in presets across Waifu2x, Real-CUGAN, RealSR, Real-ESRGAN, APISR, ClearReality, Ani4K v2, Nomos8k, AnimeJaNai / IllustrationJaNai / MangaJaNai, OpenModelDB models, and auto-routing presets (standard & TTA modes), plus dynamic custom ncnn model registration via `registerModel()`
- **Synchronous Format Conversion**: Convert image formats and resize directly via `convert()` without initializing Vulkan or loading models

---

## Install

```shell
pip install sr-vulkan -v
```

---

## Download Models & `setModelPath`

Super-resolution models are distributed separately. Download the model archive from GitHub Releases:

- **Models Download**: https://github.com/tonquer/sr-vulkan/releases

Extract the downloaded archive (e.g. to `./models`) and point `sr_vulkan` to the model root directory using `sr.setModelPath(...)` before calling `sr.initSet(...)`:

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

- See [MODELS.md](https://github.com/tonquer/sr-vulkan/blob/main/MODELS.md) for the full catalog of built-in models (86 `.param`/`.bin` weights with denoise/speed ratings and recommended use cases).
- Call `sr.getModelList()` at runtime to inspect all built-in and custom registered models along with their indices, directories, filenames, engines, and scales.
- If `setModelPath()` is not called (and `initSet(..., noDefaultPath=0)`), `sr_vulkan` falls back to its package installation directory (for compatibility with legacy `sr-vulkan-model-*` packages).

---

## Quick Start

### Super-Resolution (Async Pipeline)

```python
import time
from sr_vulkan import sr_vulkan as sr

# 1. Initialize ncnn / Vulkan
sr.setDebug(True)
sts = sr.init()
gpu_list = sr.getGpuInfo()
print("GPUs:", gpu_list)

# 2. Set the downloaded models root directory
sr.setModelPath("/path/to/models")

# 3. Configure worker thread counts (decode, proc, encode) before initSet()
sr.setThreadNum(2, 2, 2)

# 4. Select compute device (gpuId >= 0 for Vulkan GPU, or -1 for CPU fallback)
if sts < 0 or not gpu_list:
    sts = sr.initSet(gpuId=-1, cpuNum=sr.getCpuCoreNum())
else:
    sts = sr.initSet(gpuId=0)
assert sts == 0, sr.getLastError()

# 5. Enqueue a super-resolution task
with open("test/0.jpg", "rb") as f:
    img_data = f.read()

# Scale by ratio:
task_id = sr.add(
    data=img_data,
    modelIndex=sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X,
    backId=1,
    scale=2.0,
    format="png",  # "" keeps input format; supported: "", "jpg", "jpeg", "png", "bmp", "webp", "apng", "jxl"
)
# Or resize to exact output dimensions:
# task_id = sr.add(data=img_data, modelIndex=sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X, backId=1, width=1000, height=1000, format="webp", tileSize=200)
assert task_id > 0, sr.getLastError()

# 6. Retrieve result (load2 returns a structured dict; load returns (data, format, backId, tick))
res = sr.load2(0)
if res and res["data"]:
    with open(f"output.{res['format']}", "wb") as f:
        f.write(res["data"])
    print(
        f"Saved output.{res['format']} | "
        f"{res['inFormat']} {res['inWidth']}x{res['inHeight']} -> "
        f"{res['format']} {res['outWidth']}x{res['outHeight']} | "
        f"tick={res['tick']:.3f}s"
    )
else:
    print("Task failed:", res["error"] if res else sr.getLastError())

# 7. Release resources (stop() shuts down worker threads asynchronously)
sr.stop()
time.sleep(1)
```

> **Tip**: Pass `modelIndex < 0` to `sr.add()` to skip SR inference and only perform decoding, resizing, and format conversion through the async pipeline.

---

## Register Custom Models (`registerModel`)

You can dynamically register third-party ncnn super-resolution models (`.param` and `.bin` pairs) at runtime using `sr.registerModel()`:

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
sr.setThreadNum(1, 1, 1)
assert sr.initSet(gpuId=0) == 0, sr.getLastError()

# Register <models>/custom/4xNomos8k_span_otf_medium_fp16.{param,bin}
model_index = sr.registerModel(
    modelName="4xNomos8k_span_otf_medium_fp16",
    modelDir="custom",       # relative to setModelPath(), "" for root, or an absolute path
    scale=4,
    prepadding=10,
    engine="realesrgan",
)
assert model_index > 0, sr.getLastError()

# Standard mode uses model_index; TTA mode uses model_index + 1
use_index = model_index  # or model_index + 1 for TTA
print("Registered model:", sr.getModelName(use_index))

with open("test/0.jpg", "rb") as f:
    img_data = f.read()

task_id = sr.add(img_data, use_index, backId=1, scale=4.0, format="png")
assert task_id > 0, sr.getLastError()

res = sr.load2(0)
if res and res["data"]:
    with open(f"custom_out.{res['format']}", "wb") as f:
        f.write(res["data"])

sr.stop()
time.sleep(1)
```

---

## Synchronous Format Conversion & Resize (`convert`)

`sr.convert()` converts image formats and optionally resizes images synchronously without calling `init()` or `initSet()`:

```python
from sr_vulkan import sr_vulkan as sr

with open("test/0.jpg", "rb") as f:
    img_data = f.read()

sr.setWebpQuality(85)
sr.setAutoTransform(True)

# Format conversion (keep original resolution)
webp_bytes = sr.convert(img_data, "webp")

# Format conversion + resize (both width > 0 and height > 0 required to resize)
resized_bytes = sr.convert(img_data, "jxl", width=320, height=240)
```

---

## Key API Reference

For full type annotations, docstrings, and built-in `MODEL_*` constants, see [sr_vulkan/sr_vulkan.pyi](https://github.com/tonquer/sr-vulkan/blob/main/sr_vulkan/sr_vulkan.pyi).

| Category | Functions |
| :--- | :--- |
| **Lifecycle & Device** | `init()`, `getGpuInfo()`, `getGpuCoreNum(gpuId=0)`, `getCpuCoreNum()`, `setThreadNum(decodeNum, procNum, encodeNum)`, `initSet(gpuId, cpuNum=0, noDefaultPath=0)`, `stop()` |
| **Models** | `setModelPath(path=None)`, `registerModel(modelName, modelDir, scale, prepadding=-1, engine="realesrgan", noise=-1, fileName="")`, `getModelName(modelIndex)`, `getModelList()` |
| **Configuration** | `setDebug(isDebug)`, `setWebpQuality(quality)`, `setAutoTransform(flag)`, `setRealcuganSyncgap(syncgap)` |
| **Tasks & Conversion** | `add(...)`, `load(block=0)`, `load2(block=0)`, `convert(data, format, width=0, height=0)`, `remove(backIds)`, `removeWaitProc(backIds)`, `clear()` |
| **Diagnostics** | `getLastError()`, `getVersion()` |

---

## Examples & Tests

- **Demos**: See [test/](https://github.com/tonquer/sr-vulkan/tree/main/test) for complete examples:
  - [test/demo_sync_sr.py](https://github.com/tonquer/sr-vulkan/blob/main/test/demo_sync_sr.py) — Single-task super-resolution (`init` -> `setModelPath` -> `initSet` -> `add` -> `load2` -> `stop`)
  - [test/demo_threading_sr.py](https://github.com/tonquer/sr-vulkan/blob/main/test/demo_threading_sr.py) — Multi-threaded async batch super-resolution
  - [test/demo_custom_model.py](https://github.com/tonquer/sr-vulkan/blob/main/test/demo_custom_model.py) — Dynamic custom model registration with `registerModel()`
  - [test/demo_convert_fmt.py](https://github.com/tonquer/sr-vulkan/blob/main/test/demo_convert_fmt.py) — Synchronous format conversion & resizing with `convert()`
- **Model Catalog**: See [MODELS.md](https://github.com/tonquer/sr-vulkan/blob/main/MODELS.md)
- **Integration Tests**: See [test/integration/README.md](https://github.com/tonquer/sr-vulkan/blob/main/test/integration/README.md)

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
