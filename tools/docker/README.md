# Linux 与 Android 发布包

在 x86_64 Linux 上使用 Docker 构建主库和 HEIF 插件。默认从当前仓库和相邻的 `sr-vulkan-plugin-heif` 读取工作树，包括未提交的源码。两个仓库都需要先初始化子模块。编译和测试在独立工作目录里运行，不需要主机上的 Vulkan GPU、Python、NDK 或特权容器。

在主仓库根目录运行以下命令。省略平台参数会构建全部五组。

```bash
bash tools/docker/build.sh
bash tools/docker/build.sh linux-x86_64 linux-aarch64
HEIF_ROOT=/path/to/sr-vulkan-plugin-heif JOBS=6 bash tools/docker/build.sh android-arm64-v8a android-armeabi-v7a android-x86_64
```

| 设置 | 默认值 | 用途 |
| --- | --- | --- |
| `HEIF_ROOT` | `../sr-vulkan-plugin-heif` | 插件仓库 |
| `BUILD_ROOT` | `build_capi/docker` | 源码副本、下载、编译缓存、日志及单独的发布包 |
| `JOBS` | `6` | 容器内的并行编译任务数 |
| `BASE_IMAGE` | `ubuntu:22.04` | 具有 Ubuntu 22.04 软件源的基础镜像 |
| `BUILD_IMAGE` | `sr-vulkan-build:jammy` | 本地工具链镜像标签 |
| `PORTS_MIRROR` | `https://ports.ubuntu.com/ubuntu-ports` | Ubuntu ARM64 软件源。也可使用 `https://mirrors.aliyun.com/ubuntu-ports` |

镜像构建与下载依赖需要联网。Android 使用 NDK r27d 和 Chaquopy 发布的 CPython 3.11 目标头文件，下载后按 SHA-256 校验。编译容器禁用网络。切换编译器、项目版本或删除过源码后，建议设置新的 `BUILD_ROOT`，避免复用旧文件。

## 产物

每个目标在 `dist/bundles/` 下生成一个 ZIP，含五个安装包和 `SHA256SUMS`。也可从 `$BUILD_ROOT/out/main/` 和 `$BUILD_ROOT/out/heif/` 单独取用。

- `main/` 包含主库的 Standard 和 Full 原生 SDK，以及使用 Full 编解码器的 `cp38-abi3` wheel。
- `heif/` 包含可选的 HEIF 原生插件和 `py3-none` wheel。两个原生 SDK 共用它。
- 每个架构只选一种原生 SDK。Python 直接安装对应的 wheel。权重需单独提供。

## 验证范围

- Linux 使用 Ubuntu 22.04 和 GCC 11，运行 CTest、插件自动发现与手动注册测试、Python 编解码测试。aarch64 使用 QEMU 用户态模拟。若本地有完整的 Waifu2x cunet 2 倍模型，CTest 还会运行 CPU 推理。
- Linux wheel 使用 auditwheel 打包 OpenMP 运行库并检查 manylinux 兼容性。原生 SDK 使用系统的 `libgomp.so.1`。
- Android 以 API 24 为目标，静态链接 C++ 运行库。构建脚本核对每个库的 ELF 架构、导出函数、动态依赖、16 KiB 段对齐及与目标 NDK 和 Python 的符号匹配。发布前仍建议在实际应用上测试加载和 GPU 推理。
- 每组都会检查 ZIP、wheel 的 RECORD、C 头文件及两个版本的导出符号，并生成 SHA-256 清单。
