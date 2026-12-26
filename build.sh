#!/usr/bin/env bash
set -euo pipefail

LIB_NAME=sr-vulkan
TAG_NAME='v3.3.0'
PACKAGE_PREFIX=${LIB_NAME}-${TAG_NAME}
PACKAGENAME=${PACKAGE_PREFIX}-ubuntu
oldPath=`pwd`
command -v perl >/dev/null 2>&1 || { echo "Error: perl is required to build libaom" >&2; exit 1; }
command -v nasm >/dev/null 2>&1 || command -v yasm >/dev/null 2>&1 || { echo "Error: nasm or yasm is required to build libaom on x86_64" >&2; exit 1; }
# Vulkan SDK
# if [ ! -d "1.2.198.1" ];then
#       wget 'https://sdk.lunarg.com/sdk/download/1.2.198.1/linux/vulkansdk-linux-x86_64-1.2.198.1.tar.gz?Human=true' \
#       -O vulkansdk-linux-x86_64-1.2.198.1.tar.gz
#       tar -xf vulkansdk-linux-x86_64-1.2.198.1.tar.gz
#       rm -rf 1.2.198.1/source 1.2.198.1/samples
#       find 1.2.198.1 -type f | grep -v -E 'vulkan|glslang' | xargs rm
# fi
# export VULKAN_SDK=`pwd`/1.2.198.1/x86_64
mkdir -p build && cd build
rm -f sr_vulkan.so

# Python x86_64
# if [ ! -n "$PYTHON_BIN" ]; then
#       PYTHON_BIN=`which python3`
# fi
# PYTHON_DIR=`dirname $PYTHON_BIN`/../

# VERSION=`${PYTHON_BIN} -V 2>&1 | cut -d " " -f 2`
# VERSION_INFO=${VERSION:0:3}

# PYTHON_LIBRARIES=`find $PYTHON_DIR -name "libpython${VERSION_INFO}*.a"|tail -1`
# PYTHON_INCLUDE=`find $PYTHON_DIR -name "Python.h"|tail -1`
# PYTHON_INCLUDE_DIRS=`dirname $PYTHON_INCLUDE`

# echo $VERSION
# echo $PYTHON_BIN
# echo $PYTHON_LIBRARIES
# echo $PYTHON_INCLUDE_DIRS

cmake -DCMAKE_BUILD_TYPE=Release \
      -DVulkan_LIBRARY="$oldPath/VulkanSDK/linux/libvulkan.so" \
      -DVulkan_INCLUDE_DIR="$oldPath/VulkanSDK/Include" \
      -DCMAKE_VERBOSE_MAKEFILE=ON \
      -DNCNN_VULKAN=ON \
      -DNCNN_BUILD_TOOLS=OFF \
      -DNCNN_BUILD_EXAMPLES=OFF \
      ../src
cmake --build . -j
# cp libsr_vulkan.so sr_vulkan.so
strip -x sr_vulkan.so

# Package into a fresh staging directory (excluding local test results and caches)
cd "$oldPath"
rm -rf "$PACKAGENAME"
mkdir -p "$PACKAGENAME/sr_vulkan"
cp README.md LICENSE "$PACKAGENAME"
cp sr_vulkan/*.py sr_vulkan/*.pyi sr_vulkan/py.typed "$PACKAGENAME/sr_vulkan/"
cp build/sr_vulkan.so "$PACKAGENAME/sr_vulkan/"
tar --exclude='results' --exclude='sr-tmp' --exclude='__pycache__' --exclude='*.pyc' -cf - test | tar -xf - -C "$PACKAGENAME"
