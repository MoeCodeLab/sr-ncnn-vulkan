# sr-vulkan

简体中文 | [English](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/README_EN.md)

基于 [ncnn](https://github.com/Tencent/ncnn)（Vulkan GPU & CPU）的跨平台图像/视频超分辨率与多格式编解码 Python C 扩展库，整合了以下四大引擎：
- [waifu2x-ncnn-vulkan](https://github.com/nihui/waifu2x-ncnn-vulkan)
- [realcugan-ncnn-vulkan](https://github.com/nihui/realcugan-ncnn-vulkan)
- [realsr-ncnn-vulkan](https://github.com/nihui/realsr-ncnn-vulkan)
- [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)

### 核心特性
- **跨平台**：支持 Windows、Linux、macOS（Vulkan GPU 加速与 CPU 自动回退；无显卡/无 Vulkan 环境下纯 CPU 编解码接口仍可直接使用）
- **多格式图像编解码**：
  - **双向读写**：JPG/JPEG、PNG、BMP、GIF（静/动）、WebP（静/动）、APNG、JPEG XL（JXL，静/动）、AVIF（静/动，编码需 `sr.HAS_AVIF_ENCODE` 可用）、**TIFF（`.tif`/`.tiff`）**、**JPEG 2000（`.jp2`/`.j2k`）**、**ICO**（≤256×256 PNG-in-ICO 极简写）、**TGA**
  - **只读解码**：**CUR**、**PNM（`P1`–`P6`）**、**PSD**（RGB 合成层），以及通过可选插件 [sr-vulkan-plugin-heif](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) 运行时加载的 **HEIF / HEIC**
  - 内置各格式视觉无损甜点默认质量（WebP `80` / JPEG `85` / AVIF `75` / JXL `90` / GIF `90`），并支持按次通过 `quality` 覆盖
- **高精度与色彩管理**：
  - PNG / APNG / JXL / TIFF / JP2 / J2K 支持 16-bit 输入输出，PNM 支持 16-bit 输入，AVIF 支持 8/10/12-bit 输入与 8/12-bit 输出，HEIF 插件支持 8/10/12-bit 输入；导出 JPG / WebP / BMP / ICO / TGA 时自动转为 8-bit
  - 保留/提取 PNG / APNG / JXL / JPEG / WebP / AVIF / TIFF / JP2 / HEIF 的 RGB ICC 色彩配置文件；原始像素解码（`decodeRaw` / `AnimDecoder`）自动将 Display P3 等广色域 ICC 转为 sRGB
- **丰富模型与动态注册**：内置 Waifu2x、Real-CUGAN、RealSR、Real-ESRGAN、APISR、ClearReality、Ani4K v2、Nomos8k、AnimeJaNai / IllustrationJaNai / MangaJaNai、OpenModelDB 等 93 组权重与自动路由预设（89 组具体权重 + 4 组自动路由，共 186 个标准 & TTA 枚举），并支持通过 `registerModel()` 动态加载第三方 ncnn 模型
- **多种调用方式**：
  - **同步超分**：`process()` 单图直出、`processRaw()` 原始 RGB/RGBA 像素零编解码直出
  - **异步流水线**：`add()` + `load2()` 多线程并发批量处理
  - **视频超分**：`upscale_video()` 基于 FFmpeg 原始流双管道同步超分，自动适配 8-bit 与 10-bit SDR/HDR 视频；默认无损拷贝音轨，MKV 等容器直接拷贝字幕流，MP4/MOV/M4V 等容器自动将文本字幕转码为 `mov_text`（位图字幕等不兼容格式会导致 FFmpeg 封装失败，可传 `copy_subtitles=False` 跳过）
  - **免初始化纯 CPU 编解码**：无需 `init()` / `initSet()` 即可使用 `probe()` 探测头信息、`decodeRaw()` 解码裸像素（支持 `bgra` 直出 Qt `QImage`）、`AnimDecoder` 流式逐帧解码动图、`convert()` 格式互转与缩放，以及 `convertSlices()` 无 GIL 图像切片重排

---

## 工作流程图

### 1. 异步图片超分流水线（`add` → `load` / `load2`）

适合批量任务与高并发吞吐，解码、推理、编码分属独立线程池并行运转：

```text
[Python] 输入图片 bytes ──► sr.add(...)
═══════════════════════════ 进入 C++ 态（释放 GIL，独立后台线程池并行）═══════════════════════════
  │
  ▼
[C++] [Todecode 队列] ──► [Decode 线程池] (to_load: 格式探测 / EXIF 旋转 / 8·16-bit / ICC 提取)
                              │
                              ▼
[C++] [Toproc 队列]   ──► [Proc 线程池] (自动高度/灰度路由 / SharedModels LRU / Vulkan·CPU 超分)
                              │
                              ▼
[C++] [Toencode 队列] ──► [Encode 线程池] (stbir 8·16-bit 缩放 / 8-bit 格式无偏降位深 / to_save + ICC 回写)
                              │
                              ▼
[C++] [Tosave 队列] ──────────┘
═══════════════════════════ 返回 Python 态 ════════════════════════════════════════════════════════
  │
  ▼
[Python] sr.load2() 获取输出 bytes、尺寸、位深与各阶段耗时（旧接口 sr.load() 已过期）
```

### 2. 同步图片与原始像素超分（`process` / `processRaw`）

不经过异步任务队列，在调用线程内释放 GIL 直接完成并返回结果字典（与 `load2()` 结构一致），适合单图处理、测试脚本与视频逐帧调用：

```text
[同步图片超分: sr.process]
[Python] 输入图片 bytes ──► sr.process(...)
─────────────────────────── 进入 C++ 态（当前线程释放 GIL，不走异步队列）──────────────────────────
  ▼
[C++] to_load (解码 / EXIF / 8·16-bit / ICC)
  ▼
[C++] SharedModels 推理 (Vulkan / CPU)
  ▼
[C++] stbir 缩放 + to_save (编码 + ICC 回写)
─────────────────────────── 返回 Python 态 ────────────────────────────────────────────────────────
  ▼
[Python] 返回 LoadResult 字典 (含 data / format / outWidth / outHeight / bitDepth / tick 等)


[同步原始像素超分: sr.processRaw]
[Python] 原始 RGB / RGBA 缓冲 (bytes / bytearray / memoryview，8-bit 或 16-bit) ──► sr.processRaw(...)
─────────────────────────── 进入 C++ 态（当前线程释放 GIL，零图片编解码）──────────────────────────
  ▼
[C++] 直接封装为 ncnn::Mat (8-bit 走 int8 通道，16-bit 走浮点通道)
  ▼
[C++] SharedModels 推理 (Vulkan / CPU) ──► stbir 缩放 (按需缩放到 outWidth × outHeight)
─────────────────────────── 返回 Python 态 ────────────────────────────────────────────────────────
  ▼
[Python] 返回 RawProcessResult 字典 (data 为原始 RGB/RGBA 字节，含 channels / bitDepth)
```

### 3. 同步视频超分流水线（`upscale_video`，支持 8-bit / 10-bit）

无需落盘临时帧文件；解码与编码运行在独立的 FFmpeg 子进程中，通过操作系统管道天然形成三进程并发，主循环同步逐帧调用 `sr.processRaw()`，内存恒定只缓存单帧：

```text
[Python] 输入视频 ──► probe_video() ──► [外部子进程 ffprobe] (探测分辨率 / 旋转 / 帧率 / 位深 / HDR 元数据)
  │
  ├─► [外部子进程 ffmpeg 解码] (-r fps -f rawvideo -pix_fmt rgb24 或 rgb48le pipe:1)
  │        │  OS 管道缓冲
  │        ▼
  │   [Python 调度循环] 每次精确读取 1 帧原始像素 (8-bit: W×H×3 字节，10-bit+: W×H×6 字节；恒定单帧内存)
  │        │  调用 sr.processRaw(...)
  │        ▼
  │   ┌──── C++ 态（释放 GIL，Vulkan / CPU 推理）─────────────────────────────────────────────────┐
  │   │  原始像素直接封装 ncnn::Mat ──► SharedModels 推理 (10-bit+ 走 16-bit 浮点) ──► stbir 缩放 │
  │   └───────────────────────────────────────────────────────────────────────────────────────────┘
  │        │  返回超分后单帧原始像素 bytes
  │        ▼
  │   [Python 调度循环] 天然保序写入编码管道 + 触发 progress_callback（返回 False 可安全中途取消）
  │        │  OS 管道缓冲
  │        ▼
  └─► [外部子进程 ffmpeg 编码] (-f rawvideo -pix_fmt rgb24/rgb48le -s outW×outH -r fps -i pipe:0 -i 原视频)
           │  视频流编码 (默认 8-bit: libx264/yuv420p，10-bit+: libx265/yuv420p10le，支持 NVENC) + 回写色彩/HDR 标签
           │  音频与字幕流无损拷贝 (-c:a copy -c:s copy)
           ▼
       输出视频
```

---

## 安装

```shell
pip install sr-vulkan -v
```

---

## 下载模型与 `setModelPath`

超分模型权重与扩展包分开分发，请从独立模型仓库下载：

- **模型库地址**：https://github.com/moecodelab/sr-ncnn-vulkan-models

下载并整理到本地目录（例如 `./models`），在调用 `sr.initSet(...)` 之前通过 `sr.setModelPath(...)` 指定模型根目录：

```python
sr.setModelPath("/path/to/models")
```

模型根目录结构如下：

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

- 运行时可调用 `sr.getModelList()` 查看所有内置及自定义注册模型的索引、目录、文件名、引擎与倍率。
- 若未调用 `setModelPath()`（且 `initSet(..., noDefaultPath=0)`），将回退到 `sr_vulkan` 包安装目录查找模型（兼容旧版 `sr-vulkan-model-*` 包）。

---

## 快速开始

### 0. 一行文件快速超分（`upscale_image`，直接传输入/输出文件名）

适合最简单的场景：自动初始化设备、自动根据输出后缀决定格式（支持 `.jpg`/`.png`/`.webp`/`.bmp`/`.gif`/`.apng`/`.jxl`/`.avif`）、自动使用模型原生倍率：

```python
from sr_vulkan import upscale_image

res = upscale_image("input.jpg", "output.png", model_path="/path/to/models")
print(res)
# 也可自定义模型 / 倍率 / 精确尺寸 / 输出质量：
# upscale_image("in.png", "out.jxl", model_index=sr.MODEL_REALCUGAN_PRO_UP2X, scale=2.0, quality=90)
# upscale_image("in.jpg", "out.webp", width=1920, height=1080, quality=85)
```

> 若此前已手动调用过 `sr.init()` / `sr.setModelPath()` / `sr.initSet()`，`upscale_image()` 会直接复用已有设备与模型缓存，无重复初始化开销。

---

### 1. 同步单图超分（`process`，推荐日常使用）

```python
import time
from sr_vulkan import sr_vulkan as sr

# 1. 初始化 ncnn / Vulkan 并设置模型目录
sts = sr.init()
gpu_list = sr.getGpuInfo()
sr.setModelPath("/path/to/models")

# 2. 选择计算设备（无可用 Vulkan GPU 时自动回退 CPU）
if sts < 0 or not gpu_list:
    sts = sr.initSet(gpuId=-1, cpuNum=sr.getCpuCoreNum())
else:
    sts = sr.initSet(gpuId=0)
assert sts == 0, sr.getLastError()

# 3. 同步超分（支持 8-bit 与 16-bit PNG/APNG/JXL）
with open("test/0.jpg", "rb") as f:
    img_data = f.read()

# 按倍率放大：
res = sr.process(
    data=img_data,
    modelIndex=sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X,
    scale=2.0,
    format="png",  # "" 保留原格式；支持 "", "jpg", "jpeg", "png", "bmp", "gif", "webp", "apng", "jxl", "avif"
    quality=None,  # 可选 1..100 单次覆盖输出质量（不修改全局默认）
)
# 或指定精确目标宽高：
# res = sr.process(img_data, sr.MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X, width=1000, height=1000, format="webp", tileSize=200, quality=85)

if res and res["data"]:
    with open(f"output.{res['format']}", "wb") as f:
        f.write(res["data"])
    print(
        f"已保存 output.{res['format']} | "
        f"{res['inFormat']} {res['inWidth']}x{res['inHeight']} -> "
        f"{res['format']} {res['outWidth']}x{res['outHeight']} | "
        f"{res['bitDepth']}bit | 耗时 {res['tick']:.3f}s"
    )
else:
    print("超分失败:", res["error"] if res else sr.getLastError())

# 4. 释放资源（推荐 wait=True 同步等待退出，进程结束时亦会自动同步清理）
sr.stop(wait=True)
```

---

### 2. 异步批量超分（`add` + `load2`，适合多线程高吞吐）

```python
import time
from sr_vulkan import sr_vulkan as sr

sr.setDebug(True)
sts = sr.init()
gpu_list = sr.getGpuInfo()
sr.setModelPath("/path/to/models")

# 在 initSet() 之前配置解码、推理、编码线程数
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

# load2() 返回结构化字典（旧接口 load() 已过期，仅保留兼容）
res = sr.load2(0)
if res and res["data"]:
    with open(f"output_{res['backId']}.{res['format']}", "wb") as f:
        f.write(res["data"])
else:
    print("任务失败:", res["error"] if res else sr.getLastError())

sr.stop(wait=True)
```

---

### 3. 原始像素零编解码超分（`processRaw`）

直接传入交错排列的 RGB/RGBA 原始像素缓冲（支持 `bytes` / `bytearray` / `memoryview` / NumPy buffer），免去 PNG/JPG 编解码开销，支持 8-bit (`uint8`) 与 16-bit (本机字节序 `uint16`)：

```python
# 假设 raw_rgb16 为 width * height * 3 * 2 字节的 16-bit RGB 原始数据
res = sr.processRaw(
    data=raw_rgb16,
    width=1920,
    height=1080,
    channels=3,
    modelIndex=sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X,
    outWidth=3840,
    outHeight=2160,
    bitDepth=16,   # 8 或 16（默认 8）
    tileSize=0,
)
if res and res["data"]:
    out_raw_bytes = res["data"]  # 长度 = outWidth * outHeight * channels * (bitDepth // 8)
```

---

### 4. 视频超分（`upscale_video`，支持 8-bit & 10-bit）

需要本机已安装 `ffmpeg`（建议同目录带有 `ffprobe`，官网下载地址：https://www.ffmpeg.org/ ），调用前先完成 `sr.init()` 与 `sr.initSet()`：

```python
import time
from sr_vulkan import sr_vulkan as sr, upscale_video

sr.init()
sr.setModelPath("/path/to/models")
assert sr.initSet(gpuId=0) == 0, sr.getLastError()

try:
    res = upscale_video(
        ffmpeg_path="ffmpeg",           # 或完整路径，例如 r"C:\ffmpeg\bin\ffmpeg.exe"
        input_path="input.mkv",
        output_path="output_4k.mkv",
        model_index=sr.MODEL_REALESRGAN_ANIMAVIDEOV3_UP2X,
        scale=2.0,                      # 不传时自动使用所选模型原生倍率；也可传 width=..., height=...
        bit_depth="auto",               # "auto": 8-bit 源走 rgb24，10-bit+ 源自动走 rgb48le 16-bit 管线
        # vcodec="hevc_nvenc",          # 可选硬件编码器（10-bit 自动切 p010le；此时可设 crf=None 配合 extra_output_args）
        crf=18,
        preset="medium",
        copy_audio=True,                # 无损拷贝音轨
        copy_subtitles=True,            # 拷贝字幕轨
        progress_callback=lambda done, total, fps: (
            print(f"\r进度: {done}/{total or '?'} ({fps:.2f} fps)", end="", flush=True)
        ),
    )
    print("\n完成:", res)
finally:
    sr.stop(wait=True)
```

---

## 自定义模型注册（`registerModel`）

可通过 `sr.registerModel()` 在运行时动态注册任意兼容的第三方 ncnn 超分模型（`.param` + `.bin`）：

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

### 参数说明

| 参数 | 类型 | 默认值 | 说明 |
| :--- | :--- | :--- | :--- |
| `modelName` | `str` | *(必填)* | 模型逻辑名称（也是 `getModelName()` 返回值）。 |
| `modelDir` | `str` | *(必填)* | 存放 `<fileName>.param` 与 `<fileName>.bin` 的目录，支持相对 `setModelPath()` 的子目录、`""`（根目录）或绝对路径。 |
| `scale` | `int` | *(必填)* | 模型原生放大倍率（`1`、`2`、`3` 或 `4`）。 |
| `prepadding` | `int` | `-1` | 边缘填充像素数（`-1` 使用引擎默认值，`>= 0` 显式指定，如 `10`）。 |
| `engine` | `str` | `"realesrgan"` | 推理引擎：`"realesrgan"`、`"waifu2x"`、`"realcugan"` 或 `"realsr"`（不区分大小写）。 |
| `noise` | `int` | `-1` | 去噪等级（供 `"waifu2x"` / `"realcugan"` 使用）。 |
| `fileName` | `str` | `""` | 不含 `.param`/`.bin` 后缀的文件名；为空时默认与 `modelName` 相同。 |

### 返回值与行为
- 成功返回注册的奇数 `modelIndex >= 1`（标准模式），失败返回 `-1`（可用 `sr.getLastError()` 查看原因）。
- **TTA 模式**：使用 `modelIndex + 1` 即可启用同一模型的 8 倍测试时增强（TTA）。
- **幂等重复注册**：对相同 `(modelName, modelDir)` 重复调用会更新元信息并返回原 `modelIndex`。
- **设备支持**：`"realesrgan"`、`"waifu2x"`、`"realcugan"`、`"realsr"` 四大引擎均支持 Vulkan GPU（`gpuId >= 0`）与 CPU（`gpuId = -1`）。

### 示例

```python
import time
from sr_vulkan import sr_vulkan as sr

sr.init()
sr.setModelPath("/path/to/models")
assert sr.initSet(gpuId=0) == 0, sr.getLastError()

# 注册 <models>/custom/4xNomos8k_span_otf_medium_fp16.{param,bin}
model_index = sr.registerModel(
    modelName="4xNomos8k_span_otf_medium_fp16",
    modelDir="custom",
    scale=4,
    prepadding=10,
    engine="realesrgan",
)
assert model_index > 0, sr.getLastError()

use_index = model_index  # 或 model_index + 1 启用 TTA
with open("test/0.jpg", "rb") as f:
    img_data = f.read()

res = sr.process(img_data, use_index, scale=4.0, format="png")
if res and res["data"]:
    with open(f"custom_out.{res['format']}", "wb") as f:
        f.write(res["data"])

sr.stop(wait=True)
```

---

## 免初始化纯 CPU 编解码（`probe` / `decodeRaw` / `AnimDecoder` / `convert` / `convertSlices`）

以下接口均**无需调用 `init()` 或 `initSet()`**，无显卡/无 Vulkan 环境下可直接运行，全程释放 GIL；对大图自动启用保守自适应多线程，小图保持单线程零额外开销。

### 1. 元信息探测与裸像素解码（`probe` / `decodeRaw`）

```python
from sr_vulkan import sr_vulkan as sr

with open("test/0.jpg", "rb") as f:
    img_data = f.read()

# 零像素解码探测格式、尺寸、帧数、loopCount、透明通道与位深
info = sr.probe(img_data)
print(info["format"], info["width"], info["height"], info["isAnimated"], info["loopCount"])

# 解码为紧密排列的 8-bit 裸像素（支持 rgb / rgba / bgra / auto / auto_bgra）
# 动图仅解首帧；JPEG/WebP 支持快速降采样；广色域 ICC（如 Display P3）自动转 sRGB
raw = sr.decodeRaw(img_data, maxEdge=1024, pixelFormat="bgra")
if raw["errorCode"] == "ok":
    pixels = raw["data"]  # 可直接传给 Qt QImage.Format_ARGB32 (bytesPerLine = width * 4)
```

### 2. 流式逐帧动图解码（`AnimDecoder`）

支持 GIF / WebP / APNG / JXL / AVIF 动图及静态图，恒定 O(1) 帧内存，适合 UI 播放器逐帧渲染：

```python
with sr.AnimDecoder(anim_bytes, maxEdge=1080, pixelFormat="bgra") as dec:
    if dec.isValid:
        print(dec.format, dec.width, dec.height, dec.frameCount, dec.loopCount)
        while True:
            frame = dec.nextFrame()
            if frame is None:
                break
            # frame 含 data / width / height / channels / pixelFormat / durationMs / frameIndex
        dec.reset()  # 重置到第 0 帧循环播放
```

### 3. 同步格式转换与缩放（`convert`）

支持 16-bit PNG ↔ 16-bit JXL / TIFF / JP2 / 12-bit AVIF 保精度互转、静/动态 GIF 编码及 ICC 透传，返回与 `load2()` / `process()` 一致的字典结构；所有编码接口均支持按次传入 `quality`（`1..100`）临时覆盖全局默认质量（WebP `80` / JPEG `85` / AVIF `75` / JXL `90` / GIF `90`）：

```python
sr.setWebpQuality(85)
sr.setAutoTransform(True)

# 仅转换格式（保留原分辨率；支持 webp / jxl / avif / png / jpg / gif / apng / bmp / tiff / jp2 / j2k / ico / tga）
res = sr.convert(img_data, "webp")
if res and res["data"]:
    webp_bytes = res["data"]

# 转换格式、缩放并单次指定质量（不修改全局质量配置；WebP/AVIF/JXL 传 100 为无损）
resized_res = sr.convert(img_data, "jxl", width=320, height=240, quality=90)
if resized_res and resized_res["data"]:
    resized_bytes = resized_res["data"]
```

### 4. 无 GIL 图像切片重排（`convertSlices`）

将图片沿纵轴（`axis="y"`，默认）或横轴（`axis="x"`）切分为 $N$ 块（末块吸收余数 $\text{dim} \bmod N$）并按指定 0-based 顺序重排，全程在 C++ 中释放 GIL 执行，适合多线程高并发图片还原：

```python
# 1. 传整数 N：快捷倒序重排（等价于 list(range(N - 1, -1, -1))）
res = sr.convertSlices(img_data, 10, quality=80)

# 2. 传 0-based 切片顺序（slices[i] 表示输出第 i 块取自原图第 slices[i] 块），可选横向切片/转格式/缩放
res2 = sr.convertSlices(img_data, [0, 2, 1], format="jpg", axis="x", quality=85)
if res and res["errorCode"] == "ok":
    out_bytes = res["data"]
```

### 5. 支持格式总览与 HEIF/HEIC 可选插件

| 格式 | 解码 (`probe` / `decodeRaw` / 输入) | 编码 (`convert` / `add` / `process` 导出) | 位深与说明 |
| :--- | :---: | :---: | :--- |
| `jpg` / `jpeg` | ✅ | ✅ | 8-bit，支持 EXIF 旋转、ICC 与 DCT 快速降采样 |
| `png` / `apng` | ✅（含动图） | ✅（含动图） | 8/16-bit，支持 EXIF 与 ICC |
| `webp` | ✅（含动图） | ✅（含动图） | 8-bit，支持 EXIF、ICC 与原生缩放 |
| `gif` | ✅（含动图） | ✅（含动图） | 8-bit，内置调色板量化编码 |
| `jxl` | ✅（含动图） | ✅（含动图） | 8/16-bit，支持 EXIF、ICC 与无损/有损编码 |
| `avif` | ✅（含动图） | ✅（含动图，`HAS_AVIF_ENCODE`） | 8/10/12-bit 输入，8/12-bit 输出 |
| `tiff` / `tif` | ✅ | ✅ | 8/16-bit，支持 8 种 EXIF 旋转、ICC 与 Deflate 无损写出 |
| `jp2` / `j2k` | ✅ | ✅ | 8/16-bit，支持 JP2 容器与裸 J2K 码流、sYCC 与 ICC |
| `bmp` | ✅ | ✅ | 8-bit |
| `ico` / `cur` | ✅ | `ico` ✅ / `cur` ❌ | 自动选取最大尺寸条目（PNG & DIB+AND 掩码）；`ico` 支持 ≤256×256 写出，`cur` 默认回退 `png` |
| `tga` | ✅ | ✅ | 8-bit（支持无压缩与 RLE 解码，支持 24/32-bit 写出） |
| `pnm` (`pbm`/`pgm`/`ppm`) | ✅ | ❌ | 支持 `P1`–`P6`（8/16-bit）解码，默认回退 `png` |
| `psd` | ✅ | ❌ | 支持 8/16-bit RGB 合成预览层解码，默认回退 `png` |
| `heic` / `heif` | 🔌 可选插件 | ❌ | 安装 [sr-vulkan-plugin-heif](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) 后自动启用（8/10/12-bit + ICC），默认回退 `png` |

主包保持 **100% MIT 许可**且不含 HEVC 编解码二进制；如需解码 `.heic` / `.heif`，安装可选插件包即可在 `import sr_vulkan` 时自动发现并加载（也支持通过环境变量 `SR_VULKAN_HEIF_LIB` 或 `sr.registerHeifLibrary(path)` 指定系统 `libheif` 动态库）：

```python
import sr_vulkan as sr

print("HEIF plugin:", sr.hasHeifPlugin(), sr.getHeifVersion())
# 安装 sr-vulkan-plugin-heif 后，probe / decodeRaw / convert / process / AnimDecoder 自动支持 .heic/.heif
```

---

## 核心 API 速查

完整类型注解、文档字符串与内置 `MODEL_*` 常量见 [sr_vulkan/sr_vulkan.pyi](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/sr_vulkan/sr_vulkan.pyi)。

| 分类 | 函数 / 常量 |
| :--- | :--- |
| **生命周期与设备** | `init()`, `getGpuInfo()`, `getGpuCoreNum(gpuId=0)`, `getCpuCoreNum()`, `setThreadNum(decodeNum, procNum, encodeNum)`, `initSet(gpuId, cpuNum=0, noDefaultPath=0)`, `stop(wait=False)` |
| **模型管理** | `setModelPath(path=None)`, `registerModel(...)`, `unregisterModel(modelIndex)`, `getModelName(modelIndex)`, `getModelList()` |
| **全局配置** | `setDebug(isDebug)`, `setWebpQuality(quality)` *(默认 80)*, `setAvifQuality(quality)` *(默认 75)*, `setAvifSpeed(speed)` *(默认 6)*, `setJpegQuality(quality)` *(默认 85)*, `setJxlQuality(quality)` *(默认 90)*, `setGifQuality(quality)` *(默认 90)*, `setAutoTransform(flag)`, `setMaxDecodePixels(maxPixels)`, `setRealcuganSyncgap(syncgap)`, `setModelCacheSize(size)`, `getModelCacheSize()` |
| **免初始化编解码** | `probe(data, autoTransform=None)`, `decodeRaw(data, maxEdge=0, autoTransform=None, maxWidth=0, maxHeight=0, pixelFormat="auto", bitDepth=8)`, `AnimDecoder(...)`, `convert(data, format="", width=0, height=0, autoTransform=None, quality=None)`, `convertSlices(data, slices, format="", width=0, height=0, autoTransform=False, axis="y", quality=None)` |
| **HEIF 运行时插件** | `registerHeifLibrary(path)`, `hasHeifPlugin()`, `getHeifVersion()` |
| **同步超分** | `process(...)`, `processRaw(...)` |
| **异步任务队列** | `add(...)`, `load2(block=0)`, `load(block=0)` *(已过期)*, `remove(backIds)`, `removeWaitProc(backIds)`, `clear()` |
| **便捷文件与视频封装（包导出）** | `upscale_image(input_path, output_path, ...)`, `upscale_video(ffmpeg_path, input_path, output_path, ...)`, `probe_video(ffmpeg_path, input_path, ffprobe_path=None)` |
| **诊断与能力标记** | `getLastError()`, `getVersion()`, `HAS_AVIF_ENCODE`, `HAS_SYNC_STOP` |

---

## 示例与测试

- **示例脚本**：见 [test/](https://github.com/moecodelab/sr-ncnn-vulkan/tree/main/test)
  - [test/demo_sync_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_sync_sr.py) — 同步单图超分（`init` → `setModelPath` → `initSet` → `process` → `stop`）
  - [test/demo_threading_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_threading_sr.py) — 异步多线程批量超分（`add` / `load2`）
  - [test/demo_custom_model.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_custom_model.py) — 自定义模型注册与调用（`registerModel` + `process`）
  - [test/demo_convert_fmt.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_convert_fmt.py) — 同步格式转换、缩放、切片重排与单次质量覆盖（`convert` / `convertSlices`）
  - [test/demo_video_sr.py](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/demo_video_sr.py) — 同步视频超分（`upscale_video`，支持 8-bit & 10-bit）
- **集成测试说明**：见 [test/integration/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/integration/README.md)

---

## 从源码编译

先初始化所有子模块（含 `ncnn`、`libwebp`、`libjpeg-turbo`、`zlib-ng`、`libjxl`、`libavif`、`aom`、`libtiff`、`openjpeg`）。编译内置 `libaom`（AVIF 支持）需要安装 `perl`（以及 x86/x64 平台下的 `nasm` 或 `yasm`）；默认 CMake 已开启 AVIF 编码（`-DSR_ENABLE_AVIF_ENCODE=ON`，传 `OFF` 可仅保留解码以减小体积）。

```shell
git submodule update --init --recursive
pip install wheel
python setup.py bdist_wheel
```

仓库同时提供各平台辅助编译脚本（均默认编译并直接打包 `cp38-abi3` wheel 至 `dist/`）：
- Windows：`build.ps1`
- Linux（`x86_64` / `aarch64`，默认 `clang`/`clang++`）：`build_linux.sh`
- macOS（Universal2）：`build_mac.sh`
- Android（`arm64-v8a` 等）：`build_android.ps1`（Windows 宿主机）/ `build_android.sh`（Linux / WSL / macOS 宿主机）
