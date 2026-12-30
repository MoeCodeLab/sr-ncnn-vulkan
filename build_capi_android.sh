#!/usr/bin/env bash
set -euo pipefail

# Cross-compile standalone libsr_vulkan_c.so for Android (Flutter FFI / C++ NDK)
# without any Python dependency. Includes 16 KB ELF page alignment for Android 15+.
#
# Required:
#   ANDROID_NDK_HOME (or ANDROID_NDK_ROOT / ANDROID_NDK)
#
# Optional:
#   ANDROID_ABIS="arm64-v8a"            (space-separated: "arm64-v8a armeabi-v7a x86_64")
#   ANDROID_API=24                      (default: 24, minimum for Vulkan)
#   ANDROID_STL=c++_static|c++_shared   (default: c++_static for self-contained Flutter FFI)
#   SR_CODEC_PROFILE=BOTH|STANDARD|FULL (default: BOTH, MOBILE aliases STANDARD)
#   SR_ENABLE_HEIF_PLUGIN=ON|OFF        (default: ON, no HEVC binaries included)
#   FLUTTER_JNILIBS_DIR=...             (optional: auto-copy libsr_vulkan_c.so into Flutter jniLibs/<abi>/)
#   JOBS=...                            (default: nproc)

oldPath="$(cd "$(dirname "$0")" && pwd)"
source "$oldPath/tools/capi_build.sh"
ANDROID_NDK="${ANDROID_NDK_HOME:-${ANDROID_NDK_ROOT:-${ANDROID_NDK:-}}}"
if [ -z "$ANDROID_NDK" ] || [ ! -d "$ANDROID_NDK" ]; then
    echo "Error: set ANDROID_NDK_HOME (or ANDROID_NDK_ROOT) to your Android NDK directory." >&2
    exit 1
fi

TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake"
if [ ! -f "$TOOLCHAIN_FILE" ]; then
    echo "Error: android.toolchain.cmake not found at $TOOLCHAIN_FILE" >&2
    exit 1
fi

ANDROID_ABIS="${ANDROID_ABIS:-arm64-v8a}"
ANDROID_API="${ANDROID_API:-24}"
ANDROID_STL="${ANDROID_STL:-c++_static}"
SR_ENABLE_HEIF_PLUGIN="${SR_ENABLE_HEIF_PLUGIN:-ON}"
FLUTTER_JNILIBS_DIR="${FLUTTER_JNILIBS_DIR:-}"
JOBS="${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

CMAKE_ARGS=(-S "$oldPath/src")
if command -v ninja >/dev/null 2>&1; then
    CMAKE_ARGS+=(-G Ninja)
fi

for profile in "${SR_PROFILES[@]}"; do
    for ABI in $ANDROID_ABIS; do
        BDIR="$oldPath/build_capi_android_${ABI}/$profile"
        cmake "${CMAKE_ARGS[@]}" -B "$BDIR" \
            -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN_FILE" \
            -DANDROID_ABI="$ABI" \
            -DANDROID_PLATFORM="android-$ANDROID_API" \
            -DANDROID_STL="$ANDROID_STL" \
            -DCMAKE_BUILD_TYPE=Release \
            -DNCNN_VULKAN=ON \
            -DNCNN_SIMPLEVK=ON \
            -DNCNN_BUILD_TOOLS=OFF \
            -DNCNN_BUILD_EXAMPLES=OFF \
            -DVulkan_INCLUDE_DIR="$oldPath/VulkanSDK/Include" \
            -DSR_BUILD_PYTHON=OFF \
            -DSR_BUILD_CAPI=ON \
            -DSR_CAPI_SHARED=ON \
            -DSR_BUILD_CAPI_TESTS=OFF \
            -DSR_CODEC_PROFILE="$profile" \
            -DSR_ENABLE_HEIF_PLUGIN="$SR_ENABLE_HEIF_PLUGIN"

        cmake --build "$BDIR" -j"$JOBS"

        cmake -DPLATFORM="android-$ABI" -P "$BDIR/package_capi.cmake"
        SO_FILE="$BDIR/libsr_vulkan_c.so"
        echo "Built Android C-API ($ABI): $SO_FILE ($(du -h "$SO_FILE" | cut -f1))"

        if [ -n "$FLUTTER_JNILIBS_DIR" ] && [ "$profile" = "${SR_PROFILES[0]}" ]; then
            DEST="$FLUTTER_JNILIBS_DIR/$ABI"
            mkdir -p "$DEST"
            cp "$SO_FILE" "$DEST/libsr_vulkan_c.so"
            echo "Copied to $DEST/libsr_vulkan_c.so"
        fi
    done
done
