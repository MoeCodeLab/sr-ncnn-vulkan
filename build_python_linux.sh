#!/usr/bin/env bash
set -euo pipefail

# Build sr_vulkan for Linux (supports x86_64 and aarch64/arm64) using clang/clang++
# with CPython Stable ABI (cp38-abi3) and automatically package a wheel into dist/.
#
# Optional environment variables:
#   TARGET_ARCH=aarch64|x86_64       (defaults to `uname -m`)
#   CC=clang / CXX=clang++           (defaults to clang / clang++ when TOOLCHAIN_FILE is unset)
#   TOOLCHAIN_FILE=/path/to/tc.cmake (optional for cross-compiling, e.g. x86_64 -> aarch64)
#   PYTHON_BIN=python3               (Python executable used for packaging wheel)
#   PYTHON_INCLUDE_DIRS=...          (required when cross-compiling with USE_FIND_PYTHON=OFF)
#   USE_FIND_PYTHON=ON|OFF           (defaults to ON, or OFF if PYTHON_INCLUDE_DIRS is set)
#   SR_USE_LIMITED_API=ON|OFF        (defaults to ON -> cp38-abi3)
#   SR_ENABLE_AVIF_ENCODE=ON|OFF     (defaults to ON)
#   BUILD_WHEEL=ON|OFF               (defaults to ON -> builds dist/sr_vulkan-*-cp38-abi3-*.whl)
#   PLAT_NAME=...                    (defaults to auto-detected manylinux_<glibc>_<arch>)
#   BUILD_DIR=...                    (defaults to build or build_aarch64)
#   JOBS=...                         (defaults to nproc)

LIB_NAME=sr-vulkan
TAG_NAME='v3.3.0'
PACKAGE_PREFIX=${LIB_NAME}-${TAG_NAME}
oldPath="$(pwd)"

HOST_ARCH="$(uname -m)"
TARGET_ARCH="${TARGET_ARCH:-$HOST_ARCH}"
case "$TARGET_ARCH" in
    arm64|aarch64)
        TARGET_ARCH="aarch64"
        VULKAN_LIB="$oldPath/VulkanSDK/linux/libvulkan.aarch64.so"
        BUILD_DIR="${BUILD_DIR:-build_aarch64}"
        PACKAGENAME="${PACKAGE_PREFIX}-linux-aarch64"
        ;;
    x86_64|amd64)
        TARGET_ARCH="x86_64"
        VULKAN_LIB="$oldPath/VulkanSDK/linux/libvulkan.so"
        BUILD_DIR="${BUILD_DIR:-build}"
        PACKAGENAME="${PACKAGE_PREFIX}-ubuntu"
        ;;
    *)
        echo "Warning: unrecognized TARGET_ARCH='$TARGET_ARCH', using default VulkanSDK/linux/libvulkan.so" >&2
        VULKAN_LIB="$oldPath/VulkanSDK/linux/libvulkan.so"
        BUILD_DIR="${BUILD_DIR:-build_${TARGET_ARCH}}"
        PACKAGENAME="${PACKAGE_PREFIX}-linux-${TARGET_ARCH}"
        ;;
esac

command -v perl >/dev/null 2>&1 || { echo "Error: perl is required to build libaom" >&2; exit 1; }
command -v cmake >/dev/null 2>&1 || { echo "Error: cmake is required" >&2; exit 1; }
if [ "$TARGET_ARCH" = "x86_64" ]; then
    command -v nasm >/dev/null 2>&1 || command -v yasm >/dev/null 2>&1 || {
        echo "Error: nasm or yasm is required to build libaom on x86_64" >&2
        exit 1
    }
fi

SR_USE_LIMITED_API="${SR_USE_LIMITED_API:-ON}"
SR_ENABLE_AVIF_ENCODE="${SR_ENABLE_AVIF_ENCODE:-ON}"
BUILD_WHEEL="${BUILD_WHEEL:-ON}"
PYTHON_BIN="${PYTHON_BIN:-python3}"
JOBS="${JOBS:-$(nproc 2>/dev/null || echo 4)}"

CMAKE_ARGS=(
    -DCMAKE_BUILD_TYPE=Release
    "-DVulkan_LIBRARY=$VULKAN_LIB"
    "-DVulkan_INCLUDE_DIR=$oldPath/VulkanSDK/Include"
    -DCMAKE_VERBOSE_MAKEFILE=ON
    -DNCNN_VULKAN=ON
    -DNCNN_BUILD_TOOLS=OFF
    -DNCNN_BUILD_EXAMPLES=OFF
    "-DSR_USE_LIMITED_API=$SR_USE_LIMITED_API"
    "-DSR_ENABLE_AVIF_ENCODE=$SR_ENABLE_AVIF_ENCODE"
)

if [ -n "${TOOLCHAIN_FILE:-}" ]; then
    CMAKE_ARGS+=("-DCMAKE_TOOLCHAIN_FILE=$TOOLCHAIN_FILE")
else
    CC="${CC:-clang}"
    CXX="${CXX:-clang++}"
    command -v "$CC" >/dev/null 2>&1 || { echo "Error: C compiler '$CC' not found (install clang & libomp-dev)" >&2; exit 1; }
    command -v "$CXX" >/dev/null 2>&1 || { echo "Error: C++ compiler '$CXX' not found (install clang & libomp-dev)" >&2; exit 1; }
    CMAKE_ARGS+=(
        "-DCMAKE_C_COMPILER=$CC"
        "-DCMAKE_CXX_COMPILER=$CXX"
    )
fi

if [ -n "${PYTHON_INCLUDE_DIRS:-}" ]; then
    USE_FIND_PYTHON="${USE_FIND_PYTHON:-OFF}"
    CMAKE_ARGS+=("-DUSE_FIND_PYTHON=$USE_FIND_PYTHON" "-DPython3_INCLUDE_DIRS=$PYTHON_INCLUDE_DIRS")
elif [ -n "${USE_FIND_PYTHON:-}" ]; then
    CMAKE_ARGS+=("-DUSE_FIND_PYTHON=$USE_FIND_PYTHON")
fi

echo "=== Building sr_vulkan for Linux ($TARGET_ARCH) ==="
echo "  Build Dir        : $BUILD_DIR"
echo "  Limited API      : $SR_USE_LIMITED_API (cp38-abi3)"
echo "  AVIF Encode      : $SR_ENABLE_AVIF_ENCODE"
if [ -n "${TOOLCHAIN_FILE:-}" ]; then
    echo "  Toolchain File   : $TOOLCHAIN_FILE"
else
    echo "  Compilers        : $CC / $CXX"
fi

mkdir -p "$BUILD_DIR" && cd "$BUILD_DIR"
rm -f sr_vulkan.so

cmake "${CMAKE_ARGS[@]}" "$oldPath/src"
cmake --build . -j"$JOBS"

STRIP_BIN="${STRIP:-}"
if [ -z "$STRIP_BIN" ]; then
    if command -v llvm-strip >/dev/null 2>&1; then
        STRIP_BIN="llvm-strip"
    elif [ "$TARGET_ARCH" != "$HOST_ARCH" ] && command -v "${TARGET_ARCH}-linux-gnu-strip" >/dev/null 2>&1; then
        STRIP_BIN="${TARGET_ARCH}-linux-gnu-strip"
    else
        STRIP_BIN="strip"
    fi
fi
"$STRIP_BIN" --strip-unneeded sr_vulkan.so

# Package into a fresh staging directory (excluding local test results and caches)
cd "$oldPath"
rm -rf "$PACKAGENAME"
mkdir -p "$PACKAGENAME/sr_vulkan"
cp README.md LICENSE THIRD_PARTY_NOTICES.md "$PACKAGENAME"
cp sr_vulkan/*.py sr_vulkan/*.pyi sr_vulkan/py.typed "$PACKAGENAME/sr_vulkan/"
cp "$BUILD_DIR/sr_vulkan.so" "$PACKAGENAME/sr_vulkan/"
tar --exclude='results' --exclude='sr-tmp' --exclude='__pycache__' --exclude='*.pyc' -cf - test | tar -xf - -C "$PACKAGENAME"

echo "Staged output: $PACKAGENAME/sr_vulkan/sr_vulkan.so"

# Directly build a cp38-abi3 wheel into dist/ via setup2.py
if [ "$BUILD_WHEEL" = "ON" ]; then
    if ! command -v "$PYTHON_BIN" >/dev/null 2>&1; then
        echo "Error: '$PYTHON_BIN' not found; set PYTHON_BIN or BUILD_WHEEL=OFF." >&2
        exit 1
    fi
    if ! "$PYTHON_BIN" -c "import setuptools" >/dev/null 2>&1; then
        echo "Error: setuptools is required to build the wheel (install python3-setuptools python3-wheel or pip install setuptools wheel)." >&2
        exit 1
    fi

    if [ -z "${PLAT_NAME:-}" ]; then
        GLIBC_VER="$(ldd --version 2>&1 | head -n 1 | grep -oE '[0-9]+\.[0-9]+$' || true)"
        if [ -n "$GLIBC_VER" ]; then
            PLAT_NAME="manylinux_${GLIBC_VER/./_}_${TARGET_ARCH}"
        else
            PLAT_NAME="linux_${TARGET_ARCH}"
        fi
    fi

    # Preserve any pre-existing host binaries in sr_vulkan/ (e.g. sr_vulkan.pyd on mounted Windows trees)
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

    cp "$BUILD_DIR/sr_vulkan.so" "$oldPath/sr_vulkan/sr_vulkan.so"
    echo "Packaging cp38-abi3 wheel (plat-name=$PLAT_NAME)..."
    "$PYTHON_BIN" -B setup2.py bdist_wheel --plat-name="$PLAT_NAME"
    ls -lh "$oldPath"/dist/*"$PLAT_NAME"*.whl
fi
