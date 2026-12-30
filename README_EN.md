# sr-vulkan

[简体中文](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/README.md) | English

A cross-platform, multi-language image/video super-resolution and multi-format image codec engine powered by [ncnn](https://github.com/Tencent/ncnn) (Vulkan / MoltenVK GPU & CPU), integrating four super-resolution engines:

- [waifu2x-ncnn-vulkan](https://github.com/nihui/waifu2x-ncnn-vulkan)
- [realcugan-ncnn-vulkan](https://github.com/nihui/realcugan-ncnn-vulkan)
- [realsr-ncnn-vulkan](https://github.com/nihui/realsr-ncnn-vulkan)
- [Real-ESRGAN-ncnn-vulkan](https://github.com/xinntao/Real-ESRGAN-ncnn-vulkan)

> **API syntax, function references, and code examples live in dedicated per-language guides:**
> - **Python Guide & API**: [docs/python_api_en.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/python_api_en.md) (full type stubs: [sr_vulkan.pyi](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/sr_vulkan/sr_vulkan.pyi))
> - **C / C++ ABI & RAII SDK Guide**: [docs/c_cpp_api_en.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/c_cpp_api_en.md) (headers: [sr_vulkan_c.h](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/include/sr_vulkan_c.h) / [sr_vulkan.hpp](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/include/sr_vulkan.hpp))
> - **Flutter / Dart FFI Plugin Guide**: [packages/sr_vulkan_flutter/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/packages/sr_vulkan_flutter/README.md)
> - **Integration Tests**: [test/integration/README.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/test/integration/README.md)

---

## Supported Languages & Bindings

`sr-vulkan` is built around a pure C/C++ core library (`sr_core`, zero Python dependency) exporting native bindings for multiple ecosystems:

| Language / Ecosystem | Distribution | Compatibility & Highlights | Documentation |
| :--- | :--- | :--- | :--- |
| **Python** | C extension (`pip install sr-vulkan`) | Python `>= 3.8`, `cp38-abi3` Stable ABI, Python 3.13+ free-threading (no-GIL); includes high-level image/video wrappers & PyInstaller hook | [Python API Guide](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/python_api_en.md) |
| **C** | Standalone C ABI library (`sr_vulkan_c` shared/static) | C11 (`SR_ABI_VERSION = 1`), UTF-8 paths everywhere, zero Python dependency; CMake `sr_vulkan::capi` target | [C / C++ API Guide](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/c_cpp_api_en.md) |
| **C++** | Header-Only RAII SDK (`sr_vulkan.hpp`) | C++11 – C++23, built atop the C ABI for compiler- and CRT-safe ABI stability | [C / C++ API Guide](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/c_cpp_api_en.md) |
| **Dart / Flutter** | Official FFI plugin (`sr_vulkan_flutter`) | Dart `>= 3.2` / Flutter `>= 3.16`, background `Isolate` worker, `TransferableTypedData`, and `ui.Image` bridge | [Flutter Plugin Guide](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/packages/sr_vulkan_flutter/README.md) |
| **Other Languages (FFI)** | Link against `sr_vulkan_c` | Rust, Go, C#, Swift, Kotlin, etc. can bind directly to the stable C ABI in `sr_vulkan_c.h` | [include/sr_vulkan_c.h](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/include/sr_vulkan_c.h) |

All bindings expose **synchronous image & raw-pixel SR**, **asynchronous multi-threaded SR pipelines**, **stateless pure-CPU codecs (probe, raw decode, streaming animation decode, format conversion, slice rearrangement)**, and **runtime custom ncnn model registration**.

---

## Supported Operating Systems & Platforms

| Operating System | Architectures | Minimum Target / Notes | GPU Backend | Supported Bindings |
| :--- | :--- | :--- | :--- | :--- |
| **Windows** | `x86_64` / `ARM64` | Windows 10+ | Vulkan GPU / automatic CPU fallback | Python, C / C++, Flutter |
| **Linux** | `x86_64`, `aarch64` | manylinux / standard distros | Vulkan GPU / automatic CPU fallback | Python, C / C++, Flutter |
| **macOS** | Universal2 (`arm64` + `x86_64`) | macOS 11.0+ | MoltenVK (Metal, statically linked) / CPU fallback | Python, C / C++, Flutter |
| **Android** | `arm64-v8a`, `armeabi-v7a`, `x86_64` | Android API 24+ (NDK, 16 KB page aligned) | Vulkan GPU / automatic CPU fallback | C / C++, Flutter, Python (PySide6 / p4a) |
| **iOS** | `arm64` (device), `arm64`/`x86_64` (simulator) | iOS 13.0+ (static `XCFramework`) | MoltenVK (Metal, statically linked) / CPU fallback | C / C++, Flutter |

- **No GPU / No Vulkan required**: All four SR engines support full CPU fallback inference; stateless pure-CPU codecs, header probing, raw pixel decoding, and streaming animation decoding run without initializing any GPU runtime.

---

## Supported Formats

### Choosing a native SDK for C, C++ or Flutter

| Package | Included codecs | When to use it |
| --- | --- | --- |
| **Standard** | JPEG, PNG/APNG, WebP, GIF, BMP, ICO and TGA, plus read-only CUR, PNM and PSD | Smaller apps, manga readers and common image workflows |
| **Full** | Everything in Standard plus JPEG XL, AVIF (decode and encode), TIFF and JPEG 2000 (JP2/J2K) | Apps that need the extra formats or general image conversion |

Both packages use the same C ABI, C++ headers, Dart bindings and library names. Both include all four SR engines, GPU and CPU support, TTA, raw pixels, EXIF orientation and ICC-to-sRGB conversion. Model weights are distributed separately. HEIF/HEIC decoding needs an external plugin where enabled. The Python wheel still uses Full by default.

### Image Formats

| Format | Decode | Encode | Animated | Bit Depth & Notes | Codec Profile |
| :--- | :---: | :---: | :---: | :--- | :---: |
| **JPEG** (`.jpg` / `.jpeg`) | ✅ | ✅ | — | 8-bit, all 8 EXIF orientations, ICC, fast DCT downscaling | `STANDARD` / `FULL` |
| **PNG / APNG** (`.png` / `.apng`) | ✅ | ✅ | ✅ | 8 / 16-bit, EXIF, ICC, streaming frame decode | `STANDARD` / `FULL` |
| **WebP** (`.webp`) | ✅ | ✅ | ✅ | 8-bit, EXIF, ICC, native scaling, lossy & lossless | `STANDARD` / `FULL` |
| **GIF** (`.gif`) | ✅ | ✅ | ✅ | 8-bit, built-in palette quantization encoder, streaming decode | `STANDARD` / `FULL` |
| **BMP** (`.bmp`) | ✅ | ✅ | — | 8-bit | `STANDARD` / `FULL` |
| **ICO / CUR** (`.ico` / `.cur`) | ✅ | `ico` ✅ / `cur` ❌ | — | Picks largest entry (PNG & DIB+AND); `ico` write ≤256×256, `cur` defaults to `png` | `STANDARD` / `FULL` |
| **TGA** (`.tga`) | ✅ | ✅ | — | 8-bit (uncompressed & RLE decode; 24/32-bit write) | `STANDARD` / `FULL` |
| **PNM** (`.pbm` / `.pgm` / `.ppm`) | ✅ | ❌ | — | `P1`–`P6` (8 / 16-bit) decode; defaults to `png` on save | `STANDARD` / `FULL` |
| **PSD** (`.psd`) | ✅ | ❌ | — | 8 / 16-bit RGB composite layer decode; defaults to `png` on save | `STANDARD` / `FULL` |
| **JPEG XL** (`.jxl`) | ✅ | ✅ | ✅ | 8 / 16-bit, EXIF, ICC, lossy & lossless | `FULL` |
| **AVIF** (`.avif`) | ✅ | ✅* | ✅ | 8 / 10 / 12-bit input, 8 / 12-bit output (*encoding requires `SR_ENABLE_AVIF_ENCODE=ON`, enabled by default) | `FULL` |
| **TIFF** (`.tif` / `.tiff`) | ✅ | ✅ | — | 8 / 16-bit, all 8 EXIF orientations, ICC, lossless Deflate write | `FULL` |
| **JPEG 2000** (`.jp2` / `.j2k`) | ✅ | ✅ | — | 8 / 16-bit, JP2 container & raw J2K codestream, sYCC & ICC | `FULL` |
| **HEIF / HEIC** (`.heif` / `.heic`) | 🔌 Plugin | ❌ | — | 8 / 10 / 12-bit + ICC via optional [sr-vulkan-plugin-heif](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) or system `libheif`; core library remains 100% BSD-3-Clause licensed | Runtime plugin |

The [optional HEIF runtime](https://github.com/MoeCodeLab/sr-vulkan-plugin-heif) is distributed separately for Windows, Linux, macOS, Android and iOS. Use the same runtime with Standard or Full. The native scripts enable the loader by default. Check `sr_c_has_heif_plugin()` or `await worker.hasHeifPlugin()` to verify availability. See [Flutter integration](packages/sr_vulkan_flutter/README.md#optional-heif--heic-decoding).

### Color Management, Bit Depth & Build Profiles

- **High Bit-Depth & Color Fidelity**: 16-bit input/output for PNG / APNG / JXL / TIFF / JP2 / J2K and high-bit-depth input for AVIF / HEIF; automatic unbiased downcast to 8-bit when exporting to JPG / WebP / BMP / ICO / TGA. Preserves/extracts embedded RGB ICC profiles; raw pixel and animation decoders automatically convert wide-gamut ICC (e.g., Display P3) to sRGB.
- **Default Quality Sweet Spots**: Ships with visually lossless defaults (WebP `80` / JPEG `85` / AVIF `75` / JXL `90` / GIF `90`) with both global configuration and per-call overrides.

### Video Super-Resolution

- The Python package provides synchronous dual-pipe video super-resolution powered by external **FFmpeg / ffprobe** (zero temporary frame files, constant single-frame memory), supporting **8-bit and 10-bit SDR / HDR** video, color/HDR metadata preservation, lossless audio stream copy, and subtitle handling (direct copy for MKV, automatic `mov_text` transcoding for text subtitles in MP4/MOV/M4V). See the [Python API Guide](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/docs/python_api_en.md).

---

## Built-in Model Ecosystem

- **93 Built-in Model Presets (186 Standard & TTA Enums)**: 89 concrete model weights + 4 auto-routing presets spanning **Waifu2x**, **Real-CUGAN**, **RealSR**, **Real-ESRGAN**, **APISR**, **ClearReality**, **Ani4K v2**, **Nomos8k**, **AnimeJaNai / IllustrationJaNai / MangaJaNai**, and **OpenModelDB**.
- **Dynamic Custom Models**: All bindings support runtime registration of third-party ncnn models (`.param` + `.bin`) with automatic TTA support on both Vulkan GPU and CPU.
- **Separate Model Weights Repository**: Model weights are distributed separately at [sr-ncnn-vulkan-models](https://github.com/moecodelab/sr-ncnn-vulkan-models).

---

## Build Scripts Overview

Initialize submodules first: `git submodule update --init --recursive` (building bundled `libaom` requires `perl`, plus `nasm` or `yasm` on x86/x64).

| Platform | Python Extension (`cp38-abi3` wheel) | Standalone C / C++ / Flutter ABI (Zero Python) |
| :--- | :--- | :--- |
| **Windows** | `build_python_win.ps1` / `python setup.py bdist_wheel` | `build_capi_win.ps1` |
| **Linux (`x86_64` / `aarch64`)** | `build_python_linux.sh` / `python3 setup.py bdist_wheel` | `build_capi_linux.sh` |
| **macOS (Universal2)** | `build_python_mac.sh` | `build_capi_mac.sh` |
| **Android (NDK)** | `build_python_android.ps1` / `build_python_android.sh` | `build_capi_android.ps1` / `build_capi_android.sh` |
| **iOS (XCFramework)** | — | `build_capi_ios.sh` |

### Windows x64 and ARM64

Both Windows scripts default to `-Arch x64`. Use `-Arch arm64` for native Windows on Arm or `-Arch all` to build both. Install MSVC v143 ARM64/ARM64EC tools and the Windows SDK in Visual Studio Installer. The ARM64 Python build uses the host interpreter for packaging and downloads the pinned Python Software Foundation `pythonarm64` 3.11.9 NuGet SDK on first use. For offline builds, set `PYTHON_ARM64_ROOT` to a directory containing `include/Python.h` and `libs/python3.lib` for ARM64.

```powershell
.\build_capi_win.ps1 -Arch arm64
.\build_python_win.ps1 -Arch arm64
```

Use the `win_arm64` wheel with native ARM64 CPython. An x64 interpreter running under emulation requires `win_amd64`. Use the same CPU architecture for the main library, app and optional HEIF DLLs. An x64 host can compile and link ARM64 tests. Run those tests on Windows ARM64 for runtime coverage.

### Packaging both native SDKs

Run the matching `build_capi_*` script from the repository root. The default `BOTH` builds Standard and Full in separate directories. Each target architecture gets two archives under `dist/capi/`, for example `sr-vulkan-3.3.0-windows-x64-standard.zip` and `sr-vulkan-3.3.0-windows-x64-full.zip`. Each ZIP includes the library, headers, license notices and `profile.txt`. Bundle only one variant per architecture.

```powershell
.\build_capi_win.ps1                         # Both
.\build_capi_win.ps1 -CodecProfile STANDARD  # Standard only
.\build_capi_android.ps1 -AndroidNdk <NDK> -CodecProfile FULL -CopyToFlutter
```

```bash
bash build_capi_linux.sh                    # Both
SR_CODEC_PROFILE=FULL bash build_capi_mac.sh
```

`MOBILE` remains an alias for `STANDARD`. Direct CMake builds accept one profile at a time. C API builds without Python default to Standard. Check `sr_c_get_features()`, `sr::features()` or `worker.getFeatures()` before offering optional formats. See the [C/C++ build guide](docs/c_cpp_api_en.md) and [Flutter integration guide](packages/sr_vulkan_flutter/README.md).

---

## License

Released under the [BSD 3-Clause License](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/LICENSE). Third-party dependency notices are listed in [THIRD_PARTY_NOTICES.md](https://github.com/moecodelab/sr-ncnn-vulkan/blob/main/THIRD_PARTY_NOTICES.md).
