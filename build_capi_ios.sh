#!/usr/bin/env bash
set -euo pipefail

# Build static sr_vulkan_c.xcframework for iOS (device arm64 + simulator arm64/x86_64)
# with statically linked iOS MoltenVK (zero Python dependency).
#
# Required:
#   MOLTENVK_XCFRAMEWORK=/path/to/MoltenVK.xcframework
#     (download from https://github.com/KhronosGroup/MoltenVK/releases)
#
# Optional:
#   VULKAN_INCLUDE_DIR=...            (Vulkan 1.4 headers, otherwise cached under build_capi_ios)
#   SR_CODEC_PROFILE=BOTH|STANDARD|FULL (default: BOTH, MOBILE aliases STANDARD)
#   IOS_DEPLOYMENT_TARGET=13.0       (default: 13.0)
#   SR_ENABLE_HEIF_PLUGIN=ON|OFF     (default: ON, loads embedded frameworks only by default)
#   SIM_ARCHS="arm64 x86_64"         (default: "arm64 x86_64")
#   OUTPUT_DIR=build_capi_ios/out    (default: build_capi_ios/out)
#   JOBS=...                         (default: sysctl -n hw.ncpu)

oldPath="$(cd "$(dirname "$0")" && pwd)"
source "$oldPath/tools/capi_build.sh"
MOLTENVK_XCFRAMEWORK="${MOLTENVK_XCFRAMEWORK:-}"
IOS_DEPLOYMENT_TARGET="${IOS_DEPLOYMENT_TARGET:-13.0}"
SIM_ARCHS="${SIM_ARCHS:-arm64 x86_64}"
OUTPUT_ROOT="${OUTPUT_DIR:-$oldPath/build_capi_ios/out}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"
export CMAKE_BUILD_PARALLEL_LEVEL="${CMAKE_BUILD_PARALLEL_LEVEL:-$JOBS}"

if [ -z "$MOLTENVK_XCFRAMEWORK" ] || [ ! -d "$MOLTENVK_XCFRAMEWORK" ]; then
    echo "Error: set MOLTENVK_XCFRAMEWORK to your MoltenVK.xcframework directory." >&2
    exit 1
fi

DEVICE_MVK="$MOLTENVK_XCFRAMEWORK/ios-arm64/libMoltenVK.a"
SIM_MVK="$MOLTENVK_XCFRAMEWORK/ios-arm64_x86_64-simulator/libMoltenVK.a"
if [ ! -f "$DEVICE_MVK" ] || [ ! -f "$SIM_MVK" ]; then
    echo "Error: expected iOS device and simulator libMoltenVK.a inside $MOLTENVK_XCFRAMEWORK" >&2
    exit 1
fi

# Static MoltenVK requires direct Vulkan calls. ncnn also needs the Vulkan
# 1.4 subgroup flags, which older copies of VulkanSDK/Include do not define.
headers="${VULKAN_INCLUDE_DIR:-$oldPath/VulkanSDK/Include}"
if ! grep -q 'VK_SUBGROUP_FEATURE_ROTATE_CLUSTERED_BIT ' "$headers/vulkan/vulkan_core.h" 2>/dev/null; then
    if [ -n "${VULKAN_INCLUDE_DIR:-}" ]; then
        echo "VULKAN_INCLUDE_DIR must contain Vulkan 1.4 headers." >&2
        exit 1
    fi
    cache="$oldPath/build_capi_ios/Vulkan-Headers-1.4.328"
    headers="$cache/include"
    if [ ! -f "$headers/vulkan/vulkan_core.h" ]; then
        mkdir -p "$cache"
        curl -fsSL --retry 3 https://codeload.github.com/KhronosGroup/Vulkan-Headers/tar.gz/refs/tags/v1.4.328 \
            -o "$cache/source.tar.gz"
        (cd "$cache" && echo "3ad56d387179b47dd632432ccf989bbb69773e1d732692b7bbad9c4d36aa1304  source.tar.gz" | shasum -a 256 -c -)
        tar -xzf "$cache/source.tar.gz" -C "$cache" --strip-components 1
    fi
fi

build_slice() {
    local sdk="$1"
    local arch="$2"
    local mvk_lib="$3"
    local bdir="$oldPath/build_capi_ios_${sdk}_${arch}/$profile"
    local minimum="$IOS_DEPLOYMENT_TARGET"
    local deps=(deps-libjpeg-turbo deps-libpng deps-libwebp)
    if [ "$profile" = full ]; then
        deps+=(deps-libjxl deps-libavif deps-libtiff deps-openjpeg)
    fi
    if [ "$sdk" = iphonesimulator ] && [ "$arch" = arm64 ] && [ "${minimum%%.*}" -lt 14 ]; then
        minimum=14.0
    fi

    cmake -B "$bdir" -S "$oldPath/src" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_SYSTEM_NAME=iOS \
        -DCMAKE_SYSTEM_PROCESSOR="$arch" \
        -DCMAKE_OSX_SYSROOT="$(xcrun --sdk "$sdk" --show-sdk-path)" \
        -DCMAKE_OSX_ARCHITECTURES="$arch" \
        -DCMAKE_OSX_DEPLOYMENT_TARGET="$minimum" \
        -DIPHONEOS_DEPLOYMENT_TARGET="$minimum" \
        -DNCNN_OPENMP=OFF \
        -DNCNN_VULKAN=ON \
        -DNCNN_SIMPLEVK=OFF \
        -DNCNN_BUILD_TOOLS=OFF \
        -DNCNN_BUILD_EXAMPLES=OFF \
        -DUSE_STATIC_MOLTENVK=ON \
        -DVulkan_LIBRARY="$mvk_lib" \
        -DVulkan_INCLUDE_DIR="$headers" \
        -DPNG_ARM_NEON=off \
        -DSR_BUILD_PYTHON=OFF \
        -DSR_BUILD_CAPI=ON \
        -DSR_CAPI_SHARED=OFF \
        -DSR_BUILD_CAPI_TESTS=OFF \
        -DSR_ENABLE_HEIF_PLUGIN="${SR_ENABLE_HEIF_PLUGIN:-ON}" \
        -DSR_CODEC_PROFILE="$profile"

    # Nested codec builds already run in parallel.
    cmake --build "$bdir" --parallel 1 --target "${deps[@]}"
    cmake --build "$bdir" --parallel "$JOBS" --target sr_capi

    # The simulator MoltenVK archive contains both CPUs. Merge only the
    # current CPU or both intermediate archives will contain duplicate slices.
    sr_merge_apple_archive "$bdir" -arch_only "$arch" "$mvk_lib"
}

for profile in "${SR_PROFILES[@]}"; do
    OUTPUT_DIR="$(sr_output_dir "$OUTPUT_ROOT" "$profile")"
    DEVICE_DIR="$oldPath/build_capi_ios_iphoneos_arm64/$profile"
    build_slice iphoneos arm64 "$DEVICE_MVK"

    SIM_MERGED=()
    for arch in $SIM_ARCHS; do
        build_slice iphonesimulator "$arch" "$SIM_MVK"
        SIM_MERGED+=("$oldPath/build_capi_ios_iphonesimulator_${arch}/$profile/libsr_vulkan_c_merged.a")
    done

    mkdir -p "$OUTPUT_DIR/headers" "$OUTPUT_DIR/sim" "$OUTPUT_DIR/device"
    cp "$oldPath/include/sr_vulkan_c.h" "$oldPath/include/sr_vulkan_models.h" "$oldPath/include/sr_vulkan.hpp" "$OUTPUT_DIR/headers/"
    cp "$DEVICE_DIR/libsr_vulkan_c_merged.a" "$OUTPUT_DIR/device/libsr_vulkan_c.a"

    SIM_FAT="$OUTPUT_DIR/sim/libsr_vulkan_c.a"
    if [ "${#SIM_MERGED[@]}" -gt 1 ]; then
        lipo -create "${SIM_MERGED[@]}" -output "$SIM_FAT"
    else
        cp "${SIM_MERGED[0]}" "$SIM_FAT"
    fi

    rm -rf "$OUTPUT_DIR/sr_vulkan_c.xcframework"
    xcodebuild -create-xcframework \
        -library "$OUTPUT_DIR/device/libsr_vulkan_c.a" -headers "$OUTPUT_DIR/headers" \
        -library "$SIM_FAT" -headers "$OUTPUT_DIR/headers" \
        -output "$OUTPUT_DIR/sr_vulkan_c.xcframework"

    echo "iOS XCFramework ready: $OUTPUT_DIR/sr_vulkan_c.xcframework"
    cmake -DPLATFORM=ios -DMERGED_LIBRARY="$OUTPUT_DIR/sr_vulkan_c.xcframework" -P "$DEVICE_DIR/package_capi.cmake"
done
