#!/usr/bin/env bash
set -euo pipefail

# Cross-compile sr_vulkan CPython extension (.so) for Android from Linux / WSL / macOS.
# Designed for PySide6 / Qt for Python (pyside6-android-deploy / python-for-android).
#
# Required environment variables:
#   ANDROID_NDK_HOME (or ANDROID_NDK_ROOT / ANDROID_NDK)
#   PYTHON_INCLUDE_DIRS (semicolon-separated if Python.h & pyconfig.h live in different dirs)
#     OR PYTHON_PREFIX  (auto-detects include/python3.* or python-for-android Include + android-build + libpython3.*.so)
#
# Optional environment variables:
#   ANDROID_ABI=arm64-v8a|armeabi-v7a|x86_64|x86   (default: arm64-v8a)
#   ANDROID_API=24                                  (default: 24, minimum for Vulkan)
#   ANDROID_STL=c++_shared|c++_static               (default: c++_shared, matching Qt6/PySide6)
#   PYTHON_LIBRARY=/path/to/libpython3.x.so         (optional; omit for version-independent abi3)
#   SR_USE_LIMITED_API=ON|OFF                       (default: ON -> cp38-abi3)
#   SR_ENABLE_AVIF_ENCODE=ON|OFF                    (default: ON; OFF reduces .so size)
#   SR_ENABLE_IPO=OFF|ON                            (default: OFF)
#   BUILD_WHEEL=ON|OFF                              (default: ON -> builds dist/sr_vulkan-*-cp38-abi3-*.whl)
#   PLAT_NAME=...                                   (default: android_<API>_<abi>)
#   PYTHON_BIN=python3                              (Python executable used to package wheel)
#   JOBS=...                                        (default: nproc)

LIB_NAME=sr-vulkan
TAG_NAME='v3.3.0'
PACKAGE_PREFIX=${LIB_NAME}-${TAG_NAME}
oldPath="$(pwd)"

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

command -v perl >/dev/null 2>&1 || { echo "Error: perl is required to build libaom" >&2; exit 1; }
command -v cmake >/dev/null 2>&1 || { echo "Error: cmake is required" >&2; exit 1; }

ANDROID_ABI="${ANDROID_ABI:-arm64-v8a}"
ANDROID_API="${ANDROID_API:-24}"
ANDROID_STL="${ANDROID_STL:-c++_shared}"
SR_USE_LIMITED_API="${SR_USE_LIMITED_API:-ON}"
SR_ENABLE_AVIF_ENCODE="${SR_ENABLE_AVIF_ENCODE:-ON}"
SR_ENABLE_IPO="${SR_ENABLE_IPO:-OFF}"
BUILD_WHEEL="${BUILD_WHEEL:-ON}"
PLAT_NAME="${PLAT_NAME:-android_${ANDROID_API}_${ANDROID_ABI//-/_}}"
PYTHON_BIN="${PYTHON_BIN:-python3}"
JOBS="${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

PYTHON_INCLUDE_DIRS="${PYTHON_INCLUDE_DIRS:-}"
PYTHON_LIBRARY="${PYTHON_LIBRARY:-}"

if [ -n "${PYTHON_PREFIX:-}" ]; then
    if [ ! -d "$PYTHON_PREFIX" ]; then
        echo "Error: PYTHON_PREFIX directory not found: $PYTHON_PREFIX" >&2
        exit 1
    fi
    if [ -z "$PYTHON_INCLUDE_DIRS" ]; then
        inc_list=()
        for d in "$PYTHON_PREFIX"/include/python3.*; do
            if [ -f "$d/Python.h" ]; then
                inc_list+=("$d")
                break
            fi
        done
        if [ ${#inc_list[@]} -eq 0 ] && [ -f "$PYTHON_PREFIX/Include/Python.h" ]; then
            inc_list+=("$PYTHON_PREFIX/Include")
            if [ -f "$PYTHON_PREFIX/android-build/pyconfig.h" ]; then
                inc_list+=("$PYTHON_PREFIX/android-build")
            fi
        fi
        if [ ${#inc_list[@]} -gt 0 ]; then
            PYTHON_INCLUDE_DIRS="$(IFS=';'; echo "${inc_list[*]}")"
        fi
    fi
    if [ -z "$PYTHON_LIBRARY" ]; then
        found_lib="$(find "$PYTHON_PREFIX" -maxdepth 4 -type f -name 'libpython3.*.so' 2>/dev/null | head -n 1 || true)"
        if [ -n "$found_lib" ]; then
            PYTHON_LIBRARY="$found_lib"
        fi
    fi
fi

if [ -z "$PYTHON_INCLUDE_DIRS" ]; then
    echo "Error: set PYTHON_INCLUDE_DIRS (must contain Python.h and pyconfig.h) or PYTHON_PREFIX." >&2
    exit 1
fi

BUILD_DIR="${BUILD_DIR:-$oldPath/build_android_${ANDROID_ABI}}"
PACKAGENAME="${PACKAGE_PREFIX}-android-${ANDROID_ABI}"

CMAKE_ARGS=(
    "-DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN_FILE"
    "-DANDROID_ABI=$ANDROID_ABI"
    "-DANDROID_PLATFORM=android-$ANDROID_API"
    "-DANDROID_STL=$ANDROID_STL"
    -DCMAKE_BUILD_TYPE=Release
    -DNCNN_VULKAN=ON
    -DNCNN_SIMPLEVK=ON
    -DNCNN_BUILD_TOOLS=OFF
    -DNCNN_BUILD_EXAMPLES=OFF
    "-DSR_USE_LIMITED_API=$SR_USE_LIMITED_API"
    -DUSE_FIND_PYTHON=OFF
    "-DPython3_INCLUDE_DIRS=$PYTHON_INCLUDE_DIRS"
    "-DVulkan_INCLUDE_DIR=$oldPath/VulkanSDK/Include"
    "-DSR_ENABLE_AVIF_ENCODE=$SR_ENABLE_AVIF_ENCODE"
    "-DSR_ENABLE_IPO=$SR_ENABLE_IPO"
)

if command -v ninja >/dev/null 2>&1; then
    CMAKE_ARGS=(-G Ninja "${CMAKE_ARGS[@]}")
fi

if [ -n "$PYTHON_LIBRARY" ]; then
    CMAKE_ARGS+=("-DPYTHON_LIBRARY=$PYTHON_LIBRARY")
else
    echo "Warning: PYTHON_LIBRARY not set; linking with --unresolved-symbols=ignore-all." >&2
fi

echo "=== sr-vulkan Android Build ==="
echo "  NDK            : $ANDROID_NDK"
echo "  ABI / API / STL: $ANDROID_ABI / android-$ANDROID_API / $ANDROID_STL"
echo "  Python Include : $PYTHON_INCLUDE_DIRS"
echo "  Python Library : ${PYTHON_LIBRARY:-<none>}"
echo "  Limited API    : $SR_USE_LIMITED_API (cp38-abi3)"
echo "  AVIF Encode    : $SR_ENABLE_AVIF_ENCODE"
echo "  Build Dir      : $BUILD_DIR"

mkdir -p "$BUILD_DIR" && cd "$BUILD_DIR"
rm -f sr_vulkan.so

cmake "${CMAKE_ARGS[@]}" "$oldPath/src"
cmake --build . -j"$JOBS"

HOST_TAG="linux-x86_64"
if [ "$(uname -s)" = "Darwin" ]; then
    HOST_TAG="darwin-x86_64"
fi
LLVM_STRIP="$ANDROID_NDK/toolchains/llvm/prebuilt/$HOST_TAG/bin/llvm-strip"
if [ -x "$LLVM_STRIP" ]; then
    "$LLVM_STRIP" --strip-unneeded sr_vulkan.so
fi

cd "$oldPath"
rm -rf "$PACKAGENAME"
mkdir -p "$PACKAGENAME/sr_vulkan"
cp README.md LICENSE THIRD_PARTY_NOTICES.md "$PACKAGENAME"
cp sr_vulkan/*.py sr_vulkan/*.pyi sr_vulkan/py.typed "$PACKAGENAME/sr_vulkan/"
cp "$BUILD_DIR/sr_vulkan.so" "$PACKAGENAME/sr_vulkan/sr_vulkan.so"

echo "Done! Staged output: $PACKAGENAME/sr_vulkan/sr_vulkan.so"

# Directly build a cp38-abi3 Android wheel into dist/ via setup2.py
if [ "$BUILD_WHEEL" = "ON" ]; then
    if ! command -v "$PYTHON_BIN" >/dev/null 2>&1; then
        echo "Error: '$PYTHON_BIN' not found; set PYTHON_BIN or BUILD_WHEEL=OFF." >&2
        exit 1
    fi
    if ! "$PYTHON_BIN" -c "import setuptools" >/dev/null 2>&1; then
        echo "Error: setuptools is required to build the wheel (run: $PYTHON_BIN -m pip install setuptools wheel)." >&2
        exit 1
    fi

    SAVED_DIR="$(mktemp -d)"
    restore_bins() {
        rm -f "$oldPath/sr_vulkan/sr_vulkan.so"
        if [ -f "$SAVED_DIR/sr_vulkan.pyd" ]; then
            mv -f "$SAVED_DIR/sr_vulkan.pyd" "$oldPath/sr_vulkan/sr_vulkan.pyd"
        fi
        if [ -f "$SAVED_DIR/sr_vulkan.so" ]; then
            mv -f "$SAVED_DIR/sr_vulkan.so" "$oldPath/sr_vulkan/sr_vulkan.so"
        fi
        rm -rf "$SAVED_DIR"
    }
    trap restore_bins EXIT

    if [ -f "$oldPath/sr_vulkan/sr_vulkan.pyd" ]; then
        mv -f "$oldPath/sr_vulkan/sr_vulkan.pyd" "$SAVED_DIR/sr_vulkan.pyd"
    fi
    if [ -f "$oldPath/sr_vulkan/sr_vulkan.so" ]; then
        mv -f "$oldPath/sr_vulkan/sr_vulkan.so" "$SAVED_DIR/sr_vulkan.so"
    fi

    cp "$PACKAGENAME/sr_vulkan/sr_vulkan.so" "$oldPath/sr_vulkan/sr_vulkan.so"
    echo "Packaging cp38-abi3 Android wheel (plat-name=$PLAT_NAME)..."
    "$PYTHON_BIN" -B setup2.py bdist_wheel --plat-name="$PLAT_NAME"
    ls -lh "$oldPath"/dist/*"$PLAT_NAME"*.whl
fi
