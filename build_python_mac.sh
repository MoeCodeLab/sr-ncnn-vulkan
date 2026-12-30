#!/usr/bin/env bash
set -euo pipefail

# Build sr_vulkan Universal2 (x86_64 + arm64) for macOS with CPython Stable ABI
# (cp38-abi3) and automatically package a wheel into dist/.
#
# Optional environment variables:
#   PYTHON_BIN=python3               (Python executable used for packaging wheel)
#   SR_USE_LIMITED_API=ON|OFF        (defaults to ON -> cp38-abi3)
#   SR_ENABLE_AVIF_ENCODE=ON|OFF     (defaults to ON)
#   BUILD_WHEEL=ON|OFF               (defaults to ON -> builds dist/sr_vulkan-*-cp38-abi3-*.whl)
#   PLAT_NAME=...                    (defaults to macosx_10_9_universal2)
#   JOBS=...                         (defaults to sysctl -n hw.ncpu)

# export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
LIB_NAME=sr-vulkan
TAG_NAME='v3.3.0'
PACKAGE_PREFIX=${LIB_NAME}-${TAG_NAME}
PACKAGENAME=${PACKAGE_PREFIX}-macos

SR_USE_LIMITED_API="${SR_USE_LIMITED_API:-ON}"
SR_ENABLE_AVIF_ENCODE="${SR_ENABLE_AVIF_ENCODE:-ON}"
BUILD_WHEEL="${BUILD_WHEEL:-ON}"
PLAT_NAME="${PLAT_NAME:-macosx_10_9_universal2}"
PYTHON_BIN="${PYTHON_BIN:-python3}"
JOBS="${JOBS:-$(sysctl -n hw.ncpu 2>/dev/null || echo 4)}"

command -v perl >/dev/null 2>&1 || { echo "Error: perl is required to build libaom" >&2; exit 1; }
command -v nasm >/dev/null 2>&1 || command -v yasm >/dev/null 2>&1 || { echo "Error: nasm or yasm is required to build x86_64 libaom (brew install nasm)" >&2; exit 1; }

# OpemMP
oldPath=`pwd`
if [ ! -d "openmp-11.0.0.src" ];then
      wget 'https://github.com/llvm/llvm-project/releases/download/llvmorg-11.0.0/openmp-11.0.0.src.tar.xz'
      tar -xf openmp-11.0.0.src.tar.xz
      cd openmp-11.0.0.src
      sed -i'' -e '/.size __kmp_unnamed_critical_addr/d' runtime/src/z_Linux_asm.S
      sed -i'' -e 's/__kmp_unnamed_critical_addr/___kmp_unnamed_critical_addr/g' runtime/src/z_Linux_asm.S

      # OpenMP
      mkdir -p build && cd build
      cmake -DCMAKE_BUILD_TYPE=Release \
            -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
            -DCMAKE_OSX_ARCHITECTURES="arm64;x86_64" \
            -DCMAKE_INSTALL_PREFIX=install \
            -DLIBOMP_ENABLE_SHARED=OFF \
            -DLIBOMP_OMPT_SUPPORT=OFF \
            -DLIBOMP_USE_HWLOC=OFF \
            ..
      cmake --build .
      cmake --build . --target install

      # OpenMP Xcode macOS SDK
      # sudo cp install/include/* \
      #       $DEVELOPER_DIR/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/include
      # sudo cp install/lib/libomp.a \
      #       $DEVELOPER_DIR/Applications/Xcode.app/Contents/Developer/Platforms/MacOSX.platform/Developer/SDKs/MacOSX.sdk/usr/lib/

      cd ../..
fi

if [ ! -d "MoltenVK" ];then
      wget -q https://github.com/KhronosGroup/MoltenVK/releases/download/v1.2.8/MoltenVK-all.tar
      tar -xf MoltenVK-all.tar
fi

export VULKAN_SDK=`pwd`/MoltenVK/MoltenVK

PY_INC=$(python3 -c "import sysconfig; print(sysconfig.get_path('include'))")
echo "$PY_INC"

OPENMP_INCLUDE=`pwd`/openmp-11.0.0.src/build/install/include
OPENMP_LIB=`pwd`/openmp-11.0.0.src/build/install/lib/libomp.a
cp "$OPENMP_INCLUDE"/* "$VULKAN_SDK/../MoltenVK/include"

# Python x86_64
# PYTHON_BIN=/Library/Developer/CommandLineTools/Library/Frameworks/Python3.framework/Versions/3.9/bin/python3
# if [ ! -n "$PYTHON_BIN" ]; then
#       PYTHON_BIN=`which python3`
# fi
# PYTHON_DIR=`dirname $PYTHON_BIN`/../

# VERSION=`${PYTHON_BIN} -V 2>&1 | cut -d " " -f 2`
# VERSION_INFO=${VERSION:0:3}

# #PYTHON_LIBRARIES=`find $PYTHON_DIR -name "libpython${VERSION_INFO}*.dylib"|tail -1`
# PYTHON_INCLUDE=`find $PYTHON_DIR -name "Python.h"|tail -1`
# PYTHON_INCLUDE_DIRS=`dirname $PYTHON_INCLUDE`

# echo $VERSION
# echo $PYTHON_BIN
# # echo $PYTHON_LIBRARIES
# echo $PYTHON_INCLUDE_DIRS

# build x86
mkdir -p build && cd build
cmake -DCMAKE_BUILD_TYPE=Release \
      -DNCNN_VULKAN=ON \
      -DNCNN_BUILD_TOOLS=OFF \
      -DNCNN_BUILD_EXAMPLES=OFF \
      -DSR_USE_LIMITED_API="$SR_USE_LIMITED_API" \
      -DSR_ENABLE_AVIF_ENCODE="$SR_ENABLE_AVIF_ENCODE" \
      -DUSE_STATIC_MOLTENVK=ON \
      -DCMAKE_OSX_ARCHITECTURES="x86_64" \
      -DCMAKE_SYSTEM_PROCESSOR="x86_64" \
      -DCMAKE_SYSTEM_NAME="Darwin" \
      -DOpenMP_C_FLAGS="-Xclang -fopenmp -I$OPENMP_INCLUDE" \
      -DOpenMP_CXX_FLAGS="-Xclang -fopenmp -I$OPENMP_INCLUDE" \
      -DOpenMP_C_LIB_NAMES="libomp"\
      -DOpenMP_CXX_LIB_NAMES="libomp" \
      -DOpenMP_libomp_LIBRARY=$OPENMP_LIB \
      -DCMAKE_SKIP_RPATH=TRUE \
      -DCMAKE_SKIP_BUILD_RPATH=TRUE \
      -DVulkan_LIBRARY=$VULKAN_SDK/../MoltenVK/static/MoltenVK.xcframework/macos-arm64_x86_64/libMoltenVK.a \
      -DCMAKE_VERBOSE_MAKEFILE=ON \
      ../src

cmake --build . -j"$JOBS"
strip -x sr_vulkan.so
cd ..

# build arm64
mkdir -p build_arm64 && cd build_arm64
cmake -DCMAKE_BUILD_TYPE=Release \
      -DNCNN_VULKAN=ON \
      -DNCNN_BUILD_TOOLS=OFF \
      -DNCNN_BUILD_EXAMPLES=OFF \
      -DSR_USE_LIMITED_API="$SR_USE_LIMITED_API" \
      -DSR_ENABLE_AVIF_ENCODE="$SR_ENABLE_AVIF_ENCODE" \
      -DUSE_STATIC_MOLTENVK=ON \
      -DCMAKE_OSX_ARCHITECTURES="arm64" \
      -DCMAKE_SYSTEM_PROCESSOR="arm64" \
      -DCMAKE_SYSTEM_NAME="Darwin" \
      -DOpenMP_C_FLAGS="-Xclang -fopenmp -I$OPENMP_INCLUDE" \
      -DOpenMP_CXX_FLAGS="-Xclang -fopenmp -I$OPENMP_INCLUDE" \
      -DOpenMP_C_LIB_NAMES="libomp" \
      -DOpenMP_CXX_LIB_NAMES="libomp" \
      -DOpenMP_libomp_LIBRARY=$OPENMP_LIB \
      -DPNG_ARM_NEON=off \
      -DCMAKE_SKIP_RPATH=TRUE \
      -DCMAKE_SKIP_BUILD_RPATH=TRUE \
      -DVulkan_LIBRARY=$VULKAN_SDK/../MoltenVK/static/MoltenVK.xcframework/macos-arm64_x86_64/libMoltenVK.a \
      ../src
cmake --build . -j"$JOBS"
strip -x sr_vulkan.so

# Package
cd "$oldPath"
rm -rf "$PACKAGENAME"
mkdir -p "$PACKAGENAME/sr_vulkan"
cp README.md LICENSE THIRD_PARTY_NOTICES.md "$PACKAGENAME"
cp sr_vulkan/*.py sr_vulkan/*.pyi sr_vulkan/py.typed "$PACKAGENAME/sr_vulkan/"
lipo -create build/sr_vulkan.so build_arm64/sr_vulkan.so -o "$PACKAGENAME/sr_vulkan/sr_vulkan.so"
echo "Staged output: $PACKAGENAME/sr_vulkan/sr_vulkan.so"

# Directly build a cp38-abi3 Universal2 wheel into dist/ via setup2.py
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
    echo "Packaging cp38-abi3 wheel (plat-name=$PLAT_NAME)..."
    "$PYTHON_BIN" -B setup2.py bdist_wheel --plat-name="$PLAT_NAME"
    ls -lh "$oldPath"/dist/*"$PLAT_NAME"*.whl
fi

