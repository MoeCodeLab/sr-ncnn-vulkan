# sr-vulkan

简体中文 | [English](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/README_EN.md)

基于 [ncnn](https://github.com/Tencent/ncnn)（Vulkan / MoltenVK GPU & CPU）的跨平台、多语言图像/视频超分辨率与多格式图像编解码引擎，整合以下四大超分引擎：

- [waifu2x-ncnn-vulkan](https://github.com/nihui/waifu2x-ncnn-vulkan)
- [realcugan-ncnn-vulkan](https://github.com/nihui/realcugan-ncnn-vulkan)
- [realsr-ncnn-vulkan](https://github.com/nihui/realsr-ncnn-vulkan)
- [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)

> **API 语法、函数说明与代码示例已拆分至各语言独立文档：**
> - **Python 使用指南与 API**：[docs/python_api.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/python_api.md)（完整类型签名见 [sr_vulkan.pyi](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/sr_vulkan/sr_vulkan.pyi)）
> - **C / C++ ABI 与 RAII SDK 文档**：[docs/c_cpp_api.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/c_cpp_api.md)（头文件见 [sr_vulkan_c.h](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/include/sr_vulkan_c.h) / [sr_vulkan.hpp](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/include/sr_vulkan.hpp)）
> - **Flutter / Dart FFI 插件文档**：[packages/sr_vulkan_flutter/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/packages/sr_vulkan_flutter/README.md)
> - **集成测试文档**：[test/integration/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/integration/README.md)

---

## 支持的语言与接口

`sr-vulkan` 采用纯 C/C++ 核心静态库（`sr_core`，零 Python 依赖）驱动，向上导出多语言原生绑定：

| 语言 / 生态 | 交付形式 | 版本与特性 | 文档入口 |
| :--- | :--- | :--- | :--- |
| **Python** | C 扩展包（`pip install sr-vulkan`） | Python `>= 3.8`、`cp38-abi3` 稳定 ABI、Python 3.13+ Free-threading 无 GIL；内置单图/视频高层封装、PyInstaller Hook | [Python API 文档](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/python_api.md) |
| **C** | 稳定 C ABI 库（`sr_vulkan_c` 动态/静态库） | C11（`SR_ABI_VERSION = 1`），全平台 UTF-8 路径，零 Python 依赖；支持 CMake `sr_vulkan::capi` | [C / C++ API 文档](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/c_cpp_api.md) |
| **C++** | Header-Only RAII SDK（`sr_vulkan.hpp`） | C++11 – C++23，封装在纯 C ABI 之上，跨编译器版本与 Windows CRT 保持 ABI 安全 | [C / C++ API 文档](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/c_cpp_api.md) |
| **Dart / Flutter** | 官方 FFI 插件（`sr_vulkan_flutter`） | Dart `>= 3.2` / Flutter `>= 3.16`，内置后台 `Isolate` Worker、`TransferableTypedData` 与 `ui.Image` 桥接 | [Flutter 插件文档](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/packages/sr_vulkan_flutter/README.md) |
| **其他语言（FFI）** | 动态/静态链接 `sr_vulkan_c` | Rust、Go、C#、Swift、Kotlin 等可直接通过 `sr_vulkan_c.h` 稳定 C ABI 调用 | [include/sr_vulkan_c.h](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/include/sr_vulkan_c.h) |

所有语言均支持：**同步单图/原始像素超分**、**异步多线程超分流水线**、**免初始化纯 CPU 探测/裸像素解码/流式动图解码/格式互转/切片重排**，以及**运行时自定义 ncnn 模型注册**。

---

## 支持的系统与平台

| 操作系统 | 支持架构 | 最低版本 / 规范 | GPU 加速后端 | 支持的绑定 |
| :--- | :--- | :--- | :--- | :--- |
| **Windows** | `x86_64` / `ARM64` | Windows 10+ | Vulkan GPU / CPU 自动回退 | Python、C / C++、Flutter |
| **Linux** | `x86_64`、`aarch64` | manylinux / 常规发行版 | Vulkan GPU / CPU 自动回退 | Python、C / C++、Flutter |
| **macOS** | Universal2（`arm64` + `x86_64`） | macOS 11.0+ | MoltenVK（Metal，静态链接）/ CPU 自动回退 | Python、C / C++、Flutter |
| **Android** | `arm64-v8a`、`armeabi-v7a`、`x86_64` | Android API 24+（NDK，16 KB 页对齐） | Vulkan GPU / CPU 自动回退 | C / C++、Flutter、Python（PySide6 / p4a） |
| **iOS** | `arm64`（真机）、`arm64`/`x86_64`（模拟器） | iOS 13.0+（静态 `XCFramework`） | MoltenVK（Metal，静态链接）/ CPU 自动回退 | C / C++、Flutter |

- **无 GPU / 无 Vulkan 运行时可用**：四大超分引擎均完整支持 CPU 回退推理；纯 CPU 图像编解码、元信息探测、裸像素与流式动图解码无需初始化设备即可直接使用。

---

## 支持的格式

### C / C++ / Flutter 版本选择

| 版本 | 内置图片格式 | 适用场景 |
| --- | --- | --- |
| **Standard 常规版** | JPEG、PNG/APNG、WebP、GIF、BMP、ICO、TGA，另支持只读 CUR、PNM、PSD | 关注包体积的应用、漫画阅读器、日常图片超分 |
| **Full 完整版** | 包含常规版全部格式，另支持 JPEG XL、AVIF（含编码）、TIFF、JPEG 2000（JP2/J2K） | 需要扩展格式的应用、通用图片转换工具 |

两版共用 C ABI、C++ 头文件、Dart 绑定和原生库文件名，均保留四种超分引擎、GPU / CPU、TTA、裸像素、EXIF 方向处理和 ICC 转 sRGB。模型权重单独下载。HEIF / HEIC 仅在启用插件支持的平台上通过外部插件解码。Python wheel 仍默认使用 Full。

### 图像格式总览

| 格式 | 解码 | 编码 | 动图 | 位深与核心特性 | Codec Profile |
| :--- | :---: | :---: | :---: | :--- | :---: |
| **JPEG**（`.jpg` / `.jpeg`） | ✅ | ✅ | — | 8-bit，EXIF 8 方向旋转、ICC、DCT 快速降采样 | `STANDARD` / `FULL` |
| **PNG / APNG**（`.png` / `.apng`） | ✅ | ✅ | ✅ | 8 / 16-bit，EXIF、ICC、流式逐帧解码 | `STANDARD` / `FULL` |
| **WebP**（`.webp`） | ✅ | ✅ | ✅ | 8-bit，EXIF、ICC、原生缩放、有损/无损 | `STANDARD` / `FULL` |
| **GIF**（`.gif`） | ✅ | ✅ | ✅ | 8-bit，内置调色板量化编码、流式逐帧解码 | `STANDARD` / `FULL` |
| **BMP**（`.bmp`） | ✅ | ✅ | — | 8-bit | `STANDARD` / `FULL` |
| **ICO / CUR**（`.ico` / `.cur`） | ✅ | `ico` ✅ / `cur` ❌ | — | 自动选取最大条目（PNG & DIB+AND）；`ico` 支持 ≤256×256 写出，`cur` 导出默认回退 `png` | `STANDARD` / `FULL` |
| **TGA**（`.tga`） | ✅ | ✅ | — | 8-bit（无压缩 & RLE 解码，24/32-bit 写出） | `STANDARD` / `FULL` |
| **PNM**（`.pbm` / `.pgm` / `.ppm`） | ✅ | ❌ | — | 支持 `P1`–`P6`（8 / 16-bit）解码，导出默认回退 `png` | `STANDARD` / `FULL` |
| **PSD**（`.psd`） | ✅ | ❌ | — | 支持 8 / 16-bit RGB 合成预览层解码，导出默认回退 `png` | `STANDARD` / `FULL` |
| **JPEG XL**（`.jxl`） | ✅ | ✅ | ✅ | 8 / 16-bit，EXIF、ICC、有损/无损 | `FULL` |
| **AVIF**（`.avif`） | ✅ | ✅* | ✅ | 8 / 10 / 12-bit 输入，8 / 12-bit 输出（*编码需编译开启 `SR_ENABLE_AVIF_ENCODE`，默认开启） | `FULL` |
| **TIFF**（`.tif` / `.tiff`） | ✅ | ✅ | — | 8 / 16-bit，EXIF 8 方向旋转、ICC、Deflate 无损写出 | `FULL` |
| **JPEG 2000**（`.jp2` / `.j2k`） | ✅ | ✅ | — | 8 / 16-bit，JP2 容器与裸 J2K 码流、sYCC 与 ICC | `FULL` |
| **HEIF / HEIC**（`.heif` / `.heic`） | 🔌 插件 | ❌ | — | 8 / 10 / 12-bit + ICC；通过可选插件 [sr-vulkan-plugin-heif](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) 或系统 `libheif` 动态加载，主库保持 100% BSD-3-Clause 许可 | 运行时可选 |

[HEIF 解码插件](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) 独立提供 Windows、Linux、macOS、Android 和 iOS 的原生构建脚本。Standard 和 Full 共用同一份插件。原生构建脚本默认启用加载入口，实际可用性请通过 `sr_c_has_heif_plugin()` 或 `await worker.hasHeifPlugin()` 检查。各平台文件放置位置见 [Flutter 接入说明](packages/sr_vulkan_flutter/README.md#optional-heif--heic-decoding)。

### 色彩管理、位深与体积配置

- **高精度与色彩保真**：PNG / APNG / JXL / TIFF / JP2 / J2K 支持 16-bit 读写，AVIF / HEIF 支持高色深输入；导出至 JPG / WebP / BMP / ICO / TGA 时自动无偏降为 8-bit。完整保留/提取各主流格式 RGB ICC 配置；裸像素与流式动图解码自动将 Display P3 等广色域 ICC 转换至 sRGB。
- **默认质量甜点**：内置视觉无损默认质量（WebP `80` / JPEG `85` / AVIF `75` / JXL `90` / GIF `90`），支持全局配置与按次覆盖。

### 视频超分

- Python 高级封装提供基于外部 **FFmpeg / ffprobe** 双管道的同步视频超分（零临时帧落盘、恒定单帧内存），支持常见视频容器的 **8-bit 与 10-bit SDR / HDR** 超分、色彩/HDR 元数据回写、音轨无损拷贝，以及字幕流拷贝（MKV 等容器直接拷贝，MP4/MOV/M4V 自动将文本字幕转码为 `mov_text`）。详见 [Python API 文档](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/python_api.md)。

---

## 内置模型体系

- **93 组内置模型预设（186 个标准 & TTA 枚举）**：包含 89 组具体权重与 4 组自动路由预设，覆盖 **Waifu2x**、**Real-CUGAN**、**RealSR**、**Real-ESRGAN**、**APISR**、**ClearReality**、**Ani4K v2**、**Nomos8k**、**AnimeJaNai / IllustrationJaNai / MangaJaNai**、**OpenModelDB** 等。
- **自定义模型扩展**：所有语言接口均支持运行时动态注册第三方 ncnn 模型（`.param` + `.bin`），并自动支持 TTA 模式与 Vulkan/CPU 双后端。
- **独立模型仓库**：权重文件与程序库分离分发，请前往 [sr-ncnn-vulkan-models](https://github.com/moecodelab/sr-ncnn-vulkan-models) 下载。

---

## 构建脚本索引

先初始化子模块：`git submodule update --init --recursive`（编译内置 `libaom` 需要 `perl`，x86/x64 平台另需 `nasm` 或 `yasm`）。

| 目标平台 | Python 扩展（`cp38-abi3` wheel） | 独立 C / C++ / Flutter ABI 库（零 Python 依赖） |
| :--- | :--- | :--- |
| **Windows** | `build_python_win.ps1` / `python setup.py bdist_wheel` | `build_capi_win.ps1` |
| **Linux（`x86_64` / `aarch64`）** | `build_python_linux.sh` / `python3 setup.py bdist_wheel` | `build_capi_linux.sh` |
| **macOS（Universal2）** | `build_python_mac.sh` | `build_capi_mac.sh` |
| **Android（NDK）** | `build_python_android.ps1` / `build_python_android.sh` | `build_capi_android.ps1` / `build_capi_android.sh` |
| **iOS（XCFramework）** | — | `build_capi_ios.sh` |

### Windows x64 与 ARM64

两个 Windows 脚本默认使用 `-Arch x64`，传入 `-Arch arm64` 可交叉编译 Windows ARM64 原生版本，`-Arch all` 同时构建两个架构。请在 Visual Studio Installer 中安装 MSVC v143 ARM64/ARM64EC 生成工具和 Windows SDK。Python 构建由宿主解释器负责打包，首次构建 ARM64 时自动下载并校验 Python 官方 `pythonarm64` 3.11.9 NuGet 开发包。离线构建可设置 `PYTHON_ARM64_ROOT`，指向含 ARM64 版 `include/Python.h`、`libs/python3.lib` 的目录。

```powershell
.\build_capi_win.ps1 -Arch arm64
.\build_python_win.ps1 -Arch arm64
```

原生 ARM64 CPython 使用 `win_arm64` wheel，在 ARM 设备上模拟运行的 x64 Python 仍使用 `win_amd64`。应用、主库和可选 HEIF 插件的 DLL 必须保持架构一致。x64 宿主机可以编译和链接 ARM64 测试程序，实际运行测试需要 Windows ARM64 环境。

### 一键打包两种原生 SDK

在仓库根目录运行对应平台的 `build_capi_*` 脚本。默认选项 `BOTH` 会分目录构建两版，按目标平台和架构在 `dist/capi/` 下生成两个 ZIP，例如 `sr-vulkan-3.3.0-windows-x64-standard.zip` 和 `sr-vulkan-3.3.0-windows-x64-full.zip`。每个包都包含原生库、头文件、许可声明和 `profile.txt`。应用中每个架构只需集成一版。

```powershell
.\build_capi_win.ps1                         # 同时打包两版
.\build_capi_win.ps1 -CodecProfile STANDARD  # 只打包常规版
.\build_capi_android.ps1 -AndroidNdk <NDK> -CodecProfile FULL -CopyToFlutter
```

```bash
bash build_capi_linux.sh                    # 同时打包两版
SR_CODEC_PROFILE=FULL bash build_capi_mac.sh
```

旧选项 `MOBILE` 仍等价于 `STANDARD`。直接使用 CMake 时每次选择一版，单独构建 C ABI 时默认 Standard。应用可通过 `sr_c_get_features()`、`sr::features()` 或 `worker.getFeatures()` 查询实际支持的格式。详见 [C/C++ 构建说明](docs/c_cpp_api.md) 和 [Flutter 接入说明](packages/sr_vulkan_flutter/README.md)。

---

## 开源协议

本项目基于 [BSD 3-Clause License](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/LICENSE) 开源。第三方依赖版权与许可声明见 [THIRD_PARTY_NOTICES.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/THIRD_PARTY_NOTICES.md)。
