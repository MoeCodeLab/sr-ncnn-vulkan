# sr-vulkan C / C++ API & Usage Guide

[← Back to Project Home](../README_EN.md) | [简体中文](c_cpp_api.md) | English

This guide covers the standalone, zero-Python **C11 Stable ABI (`sr_vulkan_c.h`)** and **Header-Only C++11–C++23 RAII SDK (`sr_vulkan.hpp`)** built into the `sr_vulkan_c` shared/static library. It can also be consumed via FFI from Rust, Go, C#, Swift, Kotlin, Dart/Flutter, and other languages.

> For an overview of all supported languages, operating systems, and image/video formats, see [README_EN.md](../README_EN.md).

---

## Headers & Integration

Three public headers are provided under `include/`:

| Header | Target | Description |
| :--- | :--- | :--- |
| [include/sr_vulkan_c.h](../include/sr_vulkan_c.h) | C11 / FFI | Stable pure-C ABI (`SR_ABI_VERSION = 1`), UTF-8 paths on all platforms, all C++ exceptions caught at the ABI boundary |
| [include/sr_vulkan_models.h](../include/sr_vulkan_models.h) | C / C++ / FFI | 93 built-in model groups (186 standard & TTA constants `SR_MODEL_*`, plus `SR_MODEL_NONE = -1`) |
| [include/sr_vulkan.hpp](../include/sr_vulkan.hpp) | C++11 – C++23 | Header-only RAII wrapper over `sr_vulkan_c.h`; ABI-safe across compiler versions and Windows CRT configurations |

### CMake Integration (Installed Shared Library)

```cmake
find_package(sr_vulkan CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE sr_vulkan::capi)
```

> When linking statically (`-DSR_CAPI_SHARED=OFF`) on Windows, define `SR_CAPI_STATIC` (propagated automatically when using the `sr_vulkan::capi` CMake target).

---

## Quick Start (C++11+ RAII SDK)

`sr_vulkan.hpp` manages result buffers and runtime lifecycle automatically with move semantics:

```cpp
#include "sr_vulkan.hpp"
#include <fstream>
#include <iostream>
#include <vector>

static std::vector<uint8_t> read_file(const std::string& path) {
    std::ifstream ifs(path, std::ios::binary | std::ios::ate);
    if (!ifs) return {};
    std::vector<uint8_t> buf(static_cast<size_t>(ifs.tellg()));
    ifs.seekg(0);
    ifs.read(reinterpret_cast<char*>(buf.data()), static_cast<std::streamsize>(buf.size()));
    return buf;
}

int main() {
    auto img = read_file("input.jpg");

    // 1. Stateless pure-CPU probe & format conversion (no GPU init required)
    auto meta = sr::probe(img.data(), img.size());
    if (meta.ok()) {
        std::cout << meta.format() << " " << meta.width() << "x" << meta.height() << "\n";
    }
    auto webp = sr::convert(img.data(), img.size(), "webp", /*out_w=*/0, /*out_h=*/0, -1, /*quality=*/85);

    // 2. Start SR runtime (calls sr_c_stop(1) automatically on destruction)
    sr::set_model_path("/path/to/models");
    sr::ScopedRuntime runtime;
    // gpu_id=0 prefers Vulkan GPU (auto-falls back to CPU if unavailable); pass 0,0,0 threads for sync-only usage
    if (runtime.start(/*gpu_id=*/0, /*cpu_num=*/0, /*decode=*/0, /*proc=*/0, /*encode=*/0) != SR_OK) {
        std::cerr << "init failed: " << sr::last_error() << "\n";
        return 1;
    }

    // 3. Synchronous single-image super-resolution
    auto out = sr::process(
        img.data(), img.size(),
        SR_MODEL_WAIFU2X_CUNET_UP2X_DENOISE3X,
        /*scale=*/2.0f,
        /*format=*/"png"
    );
    if (out.ok()) {
        std::ofstream ofs("output.png", std::ios::binary);
        ofs.write(reinterpret_cast<const char*>(out.data()), static_cast<std::streamsize>(out.size()));
    } else {
        std::cerr << "SR failed: " << out.error_code() << " - " << out.error_message() << "\n";
    }
    return 0;
}
```

### Streaming Animation Decoder (C++ RAII)

```cpp
sr::AnimDecoder anim(anim_bytes.data(), anim_bytes.size(), /*max_edge=*/1080, 0, 0, -1, "rgba");
if (anim) {
    auto snap = anim.snapshot();
    while (true) {
        auto frame = anim.next_frame();
        if (frame.is_eof() || !frame.is_ok()) break;
        // Consume frame.pixels() / frame.width() / frame.height() / frame.duration_ms()
    }
    anim.reset();
}
```

---

## Quick Start (Pure C11 ABI)

Every result struct allocated by the library must be released with its matching `sr_c_*_free()` function:

```c
#include "sr_vulkan_c.h"
#include <stdio.h>
#include <stdlib.h>

void example_c(const uint8_t* img_data, size_t img_size) {
    /* 1. Verify ABI and inspect compile-time features */
    if (sr_c_abi_version() != SR_ABI_VERSION) return;
    uint32_t feats = sr_c_get_features();
    printf("sr-vulkan %s features=0x%08x\n", sr_c_get_version(), feats);

    /* 2. Stateless header probe */
    sr_probe_result_t pr;
    if (sr_c_probe(img_data, img_size, -1, &pr) == SR_OK && pr.is_success) {
        printf("input: %s %dx%d (animated=%d)\n", pr.format, pr.width, pr.height, pr.is_animated);
    }
    sr_c_probe_result_free(&pr);

    /* 3. Initialize compute device and run synchronous SR */
    sr_c_set_model_path("/path/to/models");
    int32_t init_rc = sr_c_init();
    int32_t gpu_id = (init_rc >= 0 && sr_c_get_gpu_count() > 0) ? 0 : -1;
    sr_c_set_thread_num(1, 1, 1);
    if (sr_c_init_set(gpu_id, 0) != SR_OK) return;

    sr_task_result_t res;
    if (sr_c_process(img_data, img_size, SR_MODEL_WAIFU2X_CUNET_UP2X, "png", 0, 0, 2.0f, 0, -1, &res) == SR_OK
        && res.is_success) {
        printf("upscaled: %dx%d (%zu bytes)\n", res.out_width, res.out_height, res.data_size);
    }
    sr_c_task_result_free(&res);

    /* 4. Asynchronous queue example (optional) */
    int32_t tid = sr_c_add(img_data, img_size, /*back_id=*/1, SR_MODEL_WAIFU2X_CUNET_UP2X, "webp", 0, 0, 2.0f, 0, 85);
    if (tid > 0) {
        sr_task_result_t async_res;
        if (sr_c_load(&async_res, /*non_blocking=*/0) == SR_OK && async_res.is_success) {
            printf("async done back_id=%d size=%zu\n", async_res.back_id, async_res.data_size);
        }
        sr_c_task_result_free(&async_res);
    }

    /* 5. Synchronous shutdown */
    sr_c_stop(1);
}
```

> **Zero-allocation animation decoding**: Pre-allocate a buffer sized by `sr_c_anim_expected_out_bytes()` and call `sr_c_anim_next_frame_into(dec, buf, buf_size, &frame)` to decode directly into caller-owned memory.

---

## Key C ABI Reference

See [include/sr_vulkan_c.h](../include/sr_vulkan_c.h) for complete signatures and struct definitions.

| Category | Functions |
| :--- | :--- |
| **Version & Capabilities** | `sr_c_abi_version()`, `sr_c_get_version()`, `sr_c_get_features()` (`SR_FEATURE_*` bitmask) |
| **Lifecycle & Diagnostics** | `sr_c_init()`, `sr_c_set_thread_num()`, `sr_c_init_set()`, `sr_c_stop(wait)`, `sr_c_clear()`, `sr_c_get_lifecycle_state()`, `sr_c_set_debug()`, `sr_c_get_last_error()` |
| **Hardware Queries** | `sr_c_get_gpu_count()`, `sr_c_get_gpu_name()`, `sr_c_get_gpu_core_num()`, `sr_c_get_cpu_core_num()` |
| **Global Config & Limits** | `sr_c_set_{webp,avif,jpeg,jxl,gif}_quality()`, `sr_c_set_avif_speed()`, `sr_c_set_auto_transform()`, `sr_c_set_realcugan_syncgap()`, `sr_c_{set,get}_max_decode_pixels()`, `sr_c_{set,get}_model_cache_size()`, `sr_c_{set,get}_queue_limits()` |
| **Model Management** | `sr_c_set_model_path()`, `sr_c_register_model()`, `sr_c_unregister_model()`, `sr_c_get_model_name()`, `sr_c_find_model_by_name()`, `sr_c_get_model_list()`, `sr_c_model_list_free()` |
| **Async SR Pipeline** | `sr_c_add()`, `sr_c_load(out, non_blocking)`, `sr_c_remove()`, `sr_c_remove_wait()` |
| **Synchronous SR** | `sr_c_process()`, `sr_c_process_raw()` |
| **Stateless CPU Codecs** | `sr_c_probe()`, `sr_c_decode_raw()`, `sr_c_convert()`, `sr_c_convert_slices()`, `sr_c_{task,decode_raw,probe}_result_free()` |
| **Streaming AnimDecoder** | `sr_c_anim_create()`, `sr_c_anim_get_snapshot()`, `sr_c_anim_expected_out_bytes()`, `sr_c_anim_next_frame()`, `sr_c_anim_next_frame_into()`, `sr_c_anim_set_target_size()`, `sr_c_anim_reset()`, `sr_c_anim_close()`, `sr_c_anim_destroy()`, `sr_c_anim_{snapshot,frame}_free()` |
| **HEIF Runtime Plugin** | `sr_c_register_heif_library()`, `sr_c_has_heif_plugin()`, `sr_c_get_heif_version()` |

---

## Examples & Native Tests

- Pure C11 end-to-end test: [test/capi/test_capi.c](../test/capi/test_capi.c)
- C++11 RAII SDK test: [test/capi/test_cpp_sdk.cpp](../test/capi/test_cpp_sdk.cpp)

---

## Building the Standalone C / C++ Library

All `build_capi_*` scripts require **no Python installation**:

| Platform | Script / Command | Key Options |
| :--- | :--- | :--- |
| **Windows** | `.\build_capi_win.ps1` | `-Arch x64\|arm64\|all` / `-CodecProfile BOTH\|STANDARD\|FULL`, `-Static`, `-InstallDir <dir>` |
| **Linux (`x86_64` / `aarch64`)** | `./build_capi_linux.sh` | `TARGET_ARCH`, `SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL`, `SR_CAPI_SHARED=ON\|OFF` |
| **macOS (Universal2)** | `./build_capi_mac.sh` | `ARCHS="arm64 x86_64"`, `SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL`, `SR_CAPI_SHARED=ON\|OFF` |
| **Android (NDK, 16 KB aligned)** | `.\build_capi_android.ps1` / `./build_capi_android.sh` | `ANDROID_ABIS`, `ANDROID_API=24`, `SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL` |
| **iOS (MoltenVK XCFramework)** | `MOLTENVK_XCFRAMEWORK=<path> ./build_capi_ios.sh` | `SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL`, `IOS_DEPLOYMENT_TARGET=13.0` |

The platform scripts default to `BOTH`. They build in separate `standard/` and `full/` directories and write a ZIP for each variant under `dist/capi/`. Choose **Standard** for common formats and **Full** for additional JPEG XL, AVIF, TIFF and JPEG 2000 support. Both include ICC conversion and share the same ABI. HEIF decoding requires a separately provided plugin where enabled.

Pass `-CodecProfile STANDARD` or `-CodecProfile FULL` in PowerShell, or set `SR_CODEC_PROFILE=STANDARD` or `FULL` in Bash. `MOBILE` aliases `STANDARD`. With both selected, Windows `-InstallDir`, Linux `INSTALL_DIR` and Apple `OUTPUT_DIR` use separate `standard/` and `full/` subdirectories. With a single profile, they use the supplied directory directly. Direct CMake builds take a single profile and default to Standard for the standalone C ABI. Use separate build trees for each profile.

For Windows ARM64, install the MSVC v143 ARM64/ARM64EC tools and a Windows SDK, then run `.\build_capi_win.ps1 -Arch arm64`. The two archives use `windows-arm64` in their names. The build directories are `build_capi/arm64/standard` and `build_capi/arm64/full`. When using `-Arch all`, `-InstallDir` includes an extra `x64/` or `arm64/` directory. On x64, ARM64 tests are linked and checked for their target machine type. Run the executables on ARM64 Windows for runtime validation.

### Building and integrating on iOS

Install full Xcode and check that `xcodebuild -showsdks` lists both `iphoneos` and `iphonesimulator`. Use a static MoltenVK XCFramework with device and simulator libraries. If the bundled Vulkan headers are too old, the script downloads and verifies Khronos Vulkan-Headers 1.4.328. For offline builds, set `VULKAN_INCLUDE_DIR` to a Vulkan 1.4 include directory containing `vulkan/` and `vk_video/`.

```bash
MOLTENVK_XCFRAMEWORK=/path/to/MoltenVK.xcframework JOBS=4 bash build_capi_ios.sh
```

Select one `sr_vulkan_c.xcframework` and choose **Do Not Embed** in Xcode. The static library includes MoltenVK. Link libc++, Metal, QuartzCore, CoreGraphics, UIKit, IOSurface, Foundation and CoreFoundation. The default deployment targets are iOS 13 for arm64 devices and x86_64 simulators, and iOS 14 for arm64 simulators. For optional HEIC decoding, set both `heif.xcframework` and `de265.xcframework` to **Embed & Sign**.

### Using CMake and CTest directly

```shell
cmake -B build_capi/full -S src \
  -DCMAKE_BUILD_TYPE=Release \
  -DSR_BUILD_PYTHON=OFF \
  -DSR_BUILD_CAPI=ON \
  -DSR_BUILD_CAPI_TESTS=ON \
  -DSR_CODEC_PROFILE=FULL
cmake --build build_capi/full --config Release
ctest --test-dir build_capi/full -C Release --output-on-failure
```
