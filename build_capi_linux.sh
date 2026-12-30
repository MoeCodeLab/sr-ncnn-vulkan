#!/usr/bin/env bash
set -euo pipefail

# Build standalone sr_vulkan C/C++ ABI library (libsr_vulkan_c.so or .a) for Linux
# without any Python dependency.
#
# Optional environment variables:
#   TARGET_ARCH=x86_64|aarch64       (default: uname -m)
#   SR_CODEC_PROFILE=BOTH|STANDARD|FULL (default: BOTH, MOBILE aliases STANDARD)
#   SR_CAPI_SHARED=ON|OFF            (default: ON)
#   SR_BUILD_CAPI_TESTS=ON|OFF       (default: ON when not cross-compiling)
#   TOOLCHAIN_FILE=/path/to/tc.cmake (optional cross-compile toolchain)
#   BUILD_DIR=...                    (default: build_capi_linux_<arch>)
#   INSTALL_DIR=...                  (optional install prefix)
#   JOBS=...                         (default: nproc)

oldPath="$(cd "$(dirname "$0")" && pwd)"
source "$oldPath/tools/capi_build.sh"
HOST_ARCH="$(uname -m)"
TARGET_ARCH="${TARGET_ARCH:-$HOST_ARCH}"
SR_CAPI_SHARED="${SR_CAPI_SHARED:-ON}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

case "$TARGET_ARCH" in
    arm64|aarch64)
        TARGET_ARCH="aarch64"
        VULKAN_LIB="$oldPath/VulkanSDK/linux/libvulkan.aarch64.so"
        ;;
    x86_64|amd64)
        TARGET_ARCH="x86_64"
        VULKAN_LIB="$oldPath/VulkanSDK/linux/libvulkan.so"
        ;;
    *)
        VULKAN_LIB="$oldPath/VulkanSDK/linux/libvulkan.so"
        ;;
esac

if [ -n "${TOOLCHAIN_FILE:-}" ]; then
    SR_BUILD_CAPI_TESTS="${SR_BUILD_CAPI_TESTS:-OFF}"
else
    SR_BUILD_CAPI_TESTS="${SR_BUILD_CAPI_TESTS:-ON}"
fi

BUILD_DIR="${BUILD_DIR:-$oldPath/build_capi_linux_${TARGET_ARCH}}"

CMAKE_ARGS=(
    -DCMAKE_BUILD_TYPE=Release
    "-DVulkan_LIBRARY=$VULKAN_LIB"
    "-DVulkan_INCLUDE_DIR=$oldPath/VulkanSDK/Include"
    -DNCNN_VULKAN=ON
    -DNCNN_SIMPLEVK=ON
    -DNCNN_BUILD_TOOLS=OFF
    -DNCNN_BUILD_EXAMPLES=OFF
    -DSR_BUILD_PYTHON=OFF
    -DSR_BUILD_CAPI=ON
    "-DSR_CAPI_SHARED=$SR_CAPI_SHARED"
    "-DSR_BUILD_CAPI_TESTS=$SR_BUILD_CAPI_TESTS"
)

if [ -n "${TOOLCHAIN_FILE:-}" ]; then
    CMAKE_ARGS+=("-DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN_FILE")
else
    CC="${CC:-clang}"
    CXX="${CXX:-clang++}"
    CMAKE_ARGS+=("-DCMAKE_C_COMPILER=$CC" "-DCMAKE_CXX_COMPILER=$CXX")
fi

for profile in "${SR_PROFILES[@]}"; do
    dir="$BUILD_DIR/$profile"
    cmake -B "$dir" -S "$oldPath/src" "${CMAKE_ARGS[@]}" -DSR_CODEC_PROFILE="$profile"
    cmake --build "$dir" --config Release -j"$JOBS"

    if [ "$SR_BUILD_CAPI_TESTS" = "ON" ]; then
        (cd "$dir" && ctest -C Release --output-on-failure)
    fi
    if [ -n "${INSTALL_DIR:-}" ]; then
        cmake --install "$dir" --config Release --component sr_sdk --prefix "$(sr_output_dir "$INSTALL_DIR" "$profile")"
    fi
    cmake -DPLATFORM="linux-$TARGET_ARCH" -P "$dir/package_capi.cmake"
done
