#!/usr/bin/env bash
set -euo pipefail

# Build Universal2 (arm64 + x86_64) standalone C/C++ ABI library (libsr_vulkan_c.dylib)
# for macOS with statically linked MoltenVK and LLVM OpenMP (zero Python dependency).
#
# Optional environment variables:
#   SR_CODEC_PROFILE=BOTH|STANDARD|FULL (default: BOTH, MOBILE aliases STANDARD)
#   SR_CAPI_SHARED=ON|OFF            (default: ON)
#   ARCHS="arm64 x86_64"             (default: "arm64 x86_64"; set single arch for fast local build)
#   MACOS_MIN_VERSION=11.0           (default: 11.0)
#   OUTPUT_DIR=build_capi_mac/out    (default: build_capi_mac/out)
#   JOBS=...                         (default: sysctl -n hw.ncpu)

oldPath="$(cd "$(dirname "$0")" && pwd)"
source "$oldPath/tools/capi_build.sh"
SR_CAPI_SHARED="${SR_CAPI_SHARED:-ON}"
ARCHS="${ARCHS:-arm64 x86_64}"
MACOS_MIN_VERSION="${MACOS_MIN_VERSION:-11.0}"
OUTPUT_ROOT="${OUTPUT_DIR:-$oldPath/build_capi_mac/out}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

OPENMP_INCLUDE="${OPENMP_INCLUDE:-$oldPath/VulkanSDK/macos/include}"
OPENMP_LIB="${OPENMP_LIB:-$oldPath/VulkanSDK/macos/libomp.a}"
MOLTENVK_LIB="${MOLTENVK_LIB:-$oldPath/VulkanSDK/macos/libMoltenVK.a}"

if [ ! -f "$MOLTENVK_LIB" ]; then
    echo "Error: MoltenVK static library not found at $MOLTENVK_LIB" >&2
    exit 1
fi

for profile in "${SR_PROFILES[@]}"; do
    OUTPUT_DIR="$(sr_output_dir "$OUTPUT_ROOT" "$profile")"
    BUILT_LIBS=()
    LIB_EXT=$([ "$SR_CAPI_SHARED" = "ON" ] && echo "dylib" || echo "a")

    for arch in $ARCHS; do
        BDIR="$oldPath/build_capi_mac_${arch}/$profile"
        cmake -B "$BDIR" -S "$oldPath/src" \
            -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_SYSTEM_NAME=Darwin \
            -DCMAKE_SYSTEM_PROCESSOR="$arch" \
            -DCMAKE_OSX_ARCHITECTURES="$arch" \
            -DCMAKE_OSX_DEPLOYMENT_TARGET="$MACOS_MIN_VERSION" \
            -DNCNN_VULKAN=ON \
            -DNCNN_SIMPLEVK=ON \
            -DNCNN_BUILD_TOOLS=OFF \
            -DNCNN_BUILD_EXAMPLES=OFF \
            -DUSE_STATIC_MOLTENVK=ON \
            -DOpenMP_C_FLAGS="-Xclang -fopenmp -I$OPENMP_INCLUDE" \
            -DOpenMP_CXX_FLAGS="-Xclang -fopenmp -I$OPENMP_INCLUDE" \
            -DOpenMP_C_LIB_NAMES=libomp \
            -DOpenMP_CXX_LIB_NAMES=libomp \
            -DOpenMP_libomp_LIBRARY="$OPENMP_LIB" \
            -DVulkan_LIBRARY="$MOLTENVK_LIB" \
            -DVulkan_INCLUDE_DIR="$oldPath/VulkanSDK/macos/include" \
            -DSR_BUILD_PYTHON=OFF \
            -DSR_BUILD_CAPI=ON \
            -DSR_CAPI_SHARED="$SR_CAPI_SHARED" \
            -DSR_BUILD_CAPI_TESTS=OFF \
            -DSR_CODEC_PROFILE="$profile"

        cmake --build "$BDIR" -j"$JOBS"
        LIB_FILE="$BDIR/libsr_vulkan_c.${LIB_EXT}"
        if [ "$SR_CAPI_SHARED" = "ON" ]; then
            strip -x "$LIB_FILE" || true
        else
            sr_merge_apple_archive "$BDIR" "$MOLTENVK_LIB" "$OPENMP_LIB"
            LIB_FILE="$BDIR/libsr_vulkan_c_merged.a"
        fi
        BUILT_LIBS+=("$LIB_FILE")
    done

    mkdir -p "$OUTPUT_DIR/lib" "$OUTPUT_DIR/include"
    cp "$oldPath/include/sr_vulkan_c.h" "$oldPath/include/sr_vulkan_models.h" "$oldPath/include/sr_vulkan.hpp" "$OUTPUT_DIR/include/"

    OUT_LIB="$OUTPUT_DIR/lib/libsr_vulkan_c.${LIB_EXT}"
    if [ "${#BUILT_LIBS[@]}" -gt 1 ]; then
        lipo -create "${BUILT_LIBS[@]}" -output "$OUT_LIB"
    else
        cp "${BUILT_LIBS[0]}" "$OUT_LIB"
    fi

    if [ "$SR_CAPI_SHARED" = "ON" ]; then
        install_name_tool -id "@rpath/libsr_vulkan_c.dylib" "$OUT_LIB" || true
    fi

    echo "macOS C-API library ready: $OUT_LIB"
    platform="macos-$arch"
    if [ "${#BUILT_LIBS[@]}" -gt 1 ]; then platform=macos-universal2; fi
    cmake -DPLATFORM="$platform" -DMERGED_LIBRARY="$OUT_LIB" -P "$BDIR/package_capi.cmake"
done
