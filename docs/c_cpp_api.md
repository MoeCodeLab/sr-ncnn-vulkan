# sr-vulkan C / C++ API 与使用指南

[← 返回项目主页](../README.md) | 简体中文 | [English](c_cpp_api_en.md)

本文档介绍 `sr-vulkan` 独立于 Python 的 **C11 稳定 ABI（`sr_vulkan_c.h`）** 与 **C++11–C++23 Header-Only RAII SDK（`sr_vulkan.hpp`）**。编译产出为 `sr_vulkan_c` 动态库或静态库，零 Python 依赖，同时可作为 Rust、Go、C#、Swift、Kotlin、Dart/Flutter 等任意语言的 FFI 底层库。

> 项目支持的语言、平台与图像/视频格式总览请参见 [README.md](../README.md)。

---

## 头文件与集成方式

安装或编译后在 `include/` 目录提供 3 个公开头文件：

| 头文件 | 适用场景 | 说明 |
| :--- | :--- | :--- |
| [include/sr_vulkan_c.h](../include/sr_vulkan_c.h) | C11 / FFI | 纯 C 稳定 ABI（`SR_ABI_VERSION = 1`），全平台统一 UTF-8 路径，内部异常在 ABI 边界捕获，不跨越边界 |
| [include/sr_vulkan_models.h](../include/sr_vulkan_models.h) | C / C++ / FFI | 内置 93 组模型（186 个标准 & TTA 索引常量 `SR_MODEL_*` 及 `SR_MODEL_NONE = -1`） |
| [include/sr_vulkan.hpp](../include/sr_vulkan.hpp) | C++11 – C++23 | 基于 `sr_vulkan_c.h` 的纯头文件 RAII 封装，跨编译器版本与 Windows CRT 配置保持 ABI 安全 |

### CMake 集成（动态库安装产物）

```cmake
find_package(sr_vulkan CONFIG REQUIRED)

add_executable(my_app main.cpp)
target_link_libraries(my_app PRIVATE sr_vulkan::capi)
```

> 若使用静态库（`-DSR_CAPI_SHARED=OFF`），在 Windows 平台需定义宏 `SR_CAPI_STATIC`（CMake `sr_vulkan::capi` 目标已自动透传）。

---

## 快速开始（C++11+ RAII SDK）

`sr_vulkan.hpp` 自动管理结果缓冲区与生命周期，支持移动语义：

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

    // 1. 免初始化纯 CPU 探测与格式转换
    auto meta = sr::probe(img.data(), img.size());
    if (meta.ok()) {
        std::cout << meta.format() << " " << meta.width() << "x" << meta.height() << "\n";
    }
    auto webp = sr::convert(img.data(), img.size(), "webp", /*out_w=*/0, /*out_h=*/0, -1, /*quality=*/85);

    // 2. 启动超分引擎（析构时自动 sr_c_stop(1)）
    sr::set_model_path("/path/to/models");
    sr::ScopedRuntime runtime;
    // gpu_id=0 优先使用 Vulkan GPU（无 GPU 时自动回退 CPU）；仅同步调用时可将线程数设为 0,0,0
    if (runtime.start(/*gpu_id=*/0, /*cpu_num=*/0, /*decode=*/0, /*proc=*/0, /*encode=*/0) != SR_OK) {
        std::cerr << "init failed: " << sr::last_error() << "\n";
        return 1;
    }

    // 3. 同步单图超分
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

### 流式动图解码（C++ RAII）

```cpp
sr::AnimDecoder anim(anim_bytes.data(), anim_bytes.size(), /*max_edge=*/1080, 0, 0, -1, "rgba");
if (anim) {
    auto snap = anim.snapshot();
    while (true) {
        auto frame = anim.next_frame();
        if (frame.is_eof() || !frame.is_ok()) break;
        // 使用 frame.pixels() / frame.width() / frame.height() / frame.duration_ms()
    }
    anim.reset();
}
```

---

## 快速开始（纯 C11 ABI）

所有由库分配的结果结构必须调用对应的 `sr_c_*_free()` 释放：

```c
#include "sr_vulkan_c.h"
#include <stdio.h>
#include <stdlib.h>

void example_c(const uint8_t* img_data, size_t img_size) {
    /* 1. 校验 ABI 与查询编译期能力 */
    if (sr_c_abi_version() != SR_ABI_VERSION) return;
    uint32_t feats = sr_c_get_features();
    printf("sr-vulkan %s features=0x%08x\n", sr_c_get_version(), feats);

    /* 2. 免初始化探测与裸像素解码 */
    sr_probe_result_t pr;
    if (sr_c_probe(img_data, img_size, -1, &pr) == SR_OK && pr.is_success) {
        printf("input: %s %dx%d (animated=%d)\n", pr.format, pr.width, pr.height, pr.is_animated);
    }
    sr_c_probe_result_free(&pr);

    /* 3. 初始化设备并执行同步超分 */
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

    /* 4. 异步流水线示例（可选） */
    int32_t tid = sr_c_add(img_data, img_size, /*back_id=*/1, SR_MODEL_WAIFU2X_CUNET_UP2X, "webp", 0, 0, 2.0f, 0, 85);
    if (tid > 0) {
        sr_task_result_t async_res;
        if (sr_c_load(&async_res, /*non_blocking=*/0) == SR_OK && async_res.is_success) {
            printf("async done back_id=%d size=%zu\n", async_res.back_id, async_res.data_size);
        }
        sr_c_task_result_free(&async_res);
    }

    /* 5. 同步释放资源 */
    sr_c_stop(1);
}
```

> **零分配动图解码**：通过 `sr_c_anim_expected_out_bytes()` 预分配固定缓冲区后，反复调用 `sr_c_anim_next_frame_into(dec, buf, buf_size, &frame)` 可直接写入调用方内存，避免逐帧堆分配。

---

## 核心 C ABI 速查

完整声明与结构体定义见 [include/sr_vulkan_c.h](../include/sr_vulkan_c.h)。

| 分类 | 函数 |
| :--- | :--- |
| **版本与能力标记** | `sr_c_abi_version()`, `sr_c_get_version()`, `sr_c_get_features()`（位掩码 `SR_FEATURE_*`） |
| **生命周期与诊断** | `sr_c_init()`, `sr_c_set_thread_num()`, `sr_c_init_set()`, `sr_c_stop(wait)`, `sr_c_clear()`, `sr_c_get_lifecycle_state()`, `sr_c_set_debug()`, `sr_c_get_last_error()` |
| **硬件查询** | `sr_c_get_gpu_count()`, `sr_c_get_gpu_name()`, `sr_c_get_gpu_core_num()`, `sr_c_get_cpu_core_num()` |
| **全局配置与限流** | `sr_c_set_{webp,avif,jpeg,jxl,gif}_quality()`, `sr_c_set_avif_speed()`, `sr_c_set_auto_transform()`, `sr_c_set_realcugan_syncgap()`, `sr_c_{set,get}_max_decode_pixels()`, `sr_c_{set,get}_model_cache_size()`, `sr_c_{set,get}_queue_limits()` |
| **模型管理** | `sr_c_set_model_path()`, `sr_c_register_model()`, `sr_c_unregister_model()`, `sr_c_get_model_name()`, `sr_c_find_model_by_name()`, `sr_c_get_model_list()`, `sr_c_model_list_free()` |
| **异步超分流水线** | `sr_c_add()`, `sr_c_load(out, non_blocking)`, `sr_c_remove()`, `sr_c_remove_wait()` |
| **同步超分** | `sr_c_process()`, `sr_c_process_raw()` |
| **免初始化编解码** | `sr_c_probe()`, `sr_c_decode_raw()`, `sr_c_convert()`, `sr_c_convert_slices()`, `sr_c_{task,decode_raw,probe}_result_free()` |
| **流式动图解码** | `sr_c_anim_create()`, `sr_c_anim_get_snapshot()`, `sr_c_anim_expected_out_bytes()`, `sr_c_anim_next_frame()`, `sr_c_anim_next_frame_into()`, `sr_c_anim_set_target_size()`, `sr_c_anim_reset()`, `sr_c_anim_close()`, `sr_c_anim_destroy()`, `sr_c_anim_{snapshot,frame}_free()` |
| **HEIF 运行时插件** | `sr_c_register_heif_library()`, `sr_c_has_heif_plugin()`, `sr_c_get_heif_version()` |

---

## 示例与原生测试

- 纯 C11 端到端测试：[test/capi/test_capi.c](../test/capi/test_capi.c)
- C++11 RAII SDK 测试：[test/capi/test_cpp_sdk.cpp](../test/capi/test_cpp_sdk.cpp)

---

## 编译独立 C / C++ 库

所有 `build_capi_*` 脚本均**无需 Python 环境**：

| 平台 | 脚本 / 命令 | 关键选项 |
| :--- | :--- | :--- |
| **Windows** | `.\build_capi_win.ps1` | `-Arch x64\|arm64\|all` / `-CodecProfile BOTH\|STANDARD\|FULL`、`-Static`、`-InstallDir <dir>` |
| **Linux (`x86_64` / `aarch64`)** | `./build_capi_linux.sh` | `TARGET_ARCH`、`SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL`、`SR_CAPI_SHARED=ON\|OFF` |
| **macOS (Universal2)** | `./build_capi_mac.sh` | `ARCHS="arm64 x86_64"`、`SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL`、`SR_CAPI_SHARED=ON\|OFF` |
| **Android (NDK, 16 KB 对齐)** | `.\build_capi_android.ps1` / `./build_capi_android.sh` | `ANDROID_ABIS`、`ANDROID_API=24`、`SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL` |
| **iOS (MoltenVK XCFramework)** | `MOLTENVK_XCFRAMEWORK=<path> ./build_capi_ios.sh` | `SR_CODEC_PROFILE=BOTH\|STANDARD\|FULL`、`IOS_DEPLOYMENT_TARGET=13.0` |

平台脚本默认使用 `BOTH`，分别在 `standard/` 和 `full/` 目录构建，在 `dist/capi/` 输出两个 ZIP。**Standard** 适合常见图片格式，**Full** 额外支持 JPEG XL、AVIF、TIFF、JPEG 2000。两版均支持 ICC 色彩转换，ABI 相同。HEIF 解码需在支持插件的平台上另配插件。

单独构建时，PowerShell 传入 `-CodecProfile STANDARD` 或 `-CodecProfile FULL`，Bash 设置 `SR_CODEC_PROFILE=STANDARD` 或 `FULL`。`MOBILE` 是 `STANDARD` 的兼容别名。双版本模式下，Windows 的 `-InstallDir`、Linux 的 `INSTALL_DIR` 和 Apple 平台的 `OUTPUT_DIR` 会分别使用 `standard/` 和 `full/` 子目录。单版本模式直接使用指定的输出目录。直接调用 CMake 时一次只选一版，单独构建 C ABI 默认 Standard，建议每版使用独立构建目录。

Windows ARM64 需要 MSVC v143 ARM64/ARM64EC 工具和 Windows SDK。运行 `.\build_capi_win.ps1 -Arch arm64` 后得到带 `windows-arm64` 的两份压缩包。构建目录为 `build_capi/arm64/standard` 和 `build_capi/arm64/full`。使用 `-Arch all` 时，`-InstallDir` 下额外按 `x64/` 和 `arm64/` 分目录。x64 主机会编译、链接并核对 ARM64 测试程序的目标架构，实际运行验证需在 ARM64 Windows 设备上完成。

### iOS 构建与集成

安装完整 Xcode，在终端用 `xcodebuild -showsdks` 确认同时列出 `iphoneos` 和 `iphonesimulator`。准备含真机和模拟器静态库的 MoltenVK XCFramework。若仓库的 Vulkan 头文件版本偏旧，脚本会下载并校验 Khronos Vulkan-Headers 1.4.328。离线编译可设置 `VULKAN_INCLUDE_DIR` 指向含 `vulkan/` 和 `vk_video/` 的 Vulkan 1.4 头文件目录。

```bash
MOLTENVK_XCFRAMEWORK=/path/to/MoltenVK.xcframework JOBS=4 bash build_capi_ios.sh
```

在 Xcode 中选择一版 `sr_vulkan_c.xcframework`，设为 **Do Not Embed**。静态库已合入 MoltenVK。链接 libc++、Metal、QuartzCore、CoreGraphics、UIKit、IOSurface、Foundation 和 CoreFoundation。默认真机 arm64 和模拟器 x86_64 的最低版本是 iOS 13，模拟器 arm64 为 iOS 14。若需要 HEIC 解码，将可选的 `heif.xcframework` 和 `de265.xcframework` 同时设为 **Embed & Sign**。

### 直接使用 CMake 和 CTest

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
