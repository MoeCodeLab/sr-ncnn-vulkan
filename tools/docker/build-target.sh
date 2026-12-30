#!/usr/bin/env bash
set -euo pipefail
export CMAKE_BUILD_PARALLEL_LEVEL="${JOBS:-6}"
base=/work
arch=$1
source_dir="$base/src/main"
build="$base/work/$arch"
export ANDROID_NDK_HOME="$base/in/android-ndk-r27d"
mkdir -p "$build" "$base/out/main" "$base/out/heif"
common=(-G Ninja -DCMAKE_BUILD_TYPE=Release -DSR_ENABLE_IPO=OFF -DSR_BUILD_CAPI=ON -DSR_CAPI_SHARED=ON -DSR_ENABLE_HEIF_PLUGIN=ON -DNCNN_VULKAN=ON -DNCNN_SIMPLEVK=ON -DNCNN_BUILD_EXAMPLES=OFF -DNCNN_BUILD_TOOLS=OFF "-DVulkan_INCLUDE_DIR=$source_dir/VulkanSDK/Include" -DUSE_FIND_PYTHON=OFF -DSR_USE_LIMITED_API=ON)
case "$arch" in
 linux-x86_64)
  plat=manylinux_2_35_x86_64; strip=strip; hdr=/usr/include/python3.10
  common+=(-DSR_BUILD_CAPI_TESTS=ON "-DVulkan_LIBRARY=$source_dir/VulkanSDK/linux/libvulkan.so") ;;
 linux-aarch64)
  plat=manylinux_2_35_aarch64; strip=aarch64-linux-gnu-strip
  hdr="/opt/sr/arm/root/usr/include/python3.10;/opt/sr/arm/root/usr/include"
  common+=(-DSR_BUILD_CAPI_TESTS=ON "-DCMAKE_TOOLCHAIN_FILE=$base/tools/aarch64.cmake" "-DVulkan_LIBRARY=$source_dir/VulkanSDK/linux/libvulkan.aarch64.so") ;;
 android-*)
  abi=${arch#android-}
  plat="android_24_${abi//-/_}"
  strip="$ANDROID_NDK_HOME/toolchains/llvm/prebuilt/linux-x86_64/bin/llvm-strip"
  hdr="$base/in/py-$abi/include/python3.11"
  common+=("-DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK_HOME/build/cmake/android.toolchain.cmake" "-DANDROID_ABI=$abi" -DANDROID_PLATFORM=android-24 -DANDROID_STL=c++_static -DANDROID_SUPPORT_FLEXIBLE_PAGE_SIZES=ON -DSR_BUILD_CAPI_TESTS=OFF) ;;
 *) exit 2 ;;
esac
cd "$source_dir"
if [ "${2:-}" = heif ]; then
 cd "$base/src/heif"
 case "$arch" in
 linux-*)
    target=ubuntu
    if [ "$arch" = linux-aarch64 ]; then
      target=linux-aarch64
      export TOOLCHAIN_FILE=/work/tools/aarch64.cmake
    fi
    TARGET_ARCH="${arch#linux-}" JOBS=1 CMAKE_GENERATOR=Ninja bash build_capi_linux.sh
    cmake -DTARGET_NAME="$target" "-DSTAGE=$PWD/build/native/$arch/stage" -DPYTHON_BIN=python3 -DBUILD_WHEEL=ON "-DPLAT_NAME=$plat" -P cmake/package_python.cmake ;;
 android-*)
    ANDROID_ABIS="$abi" JOBS=1 bash build_capi_android.sh
    stage="$PWD/build/native/$arch/stage"
    "$strip" --strip-unneeded "$stage/lib/libheif.so" "$stage/lib/libde265.so"
    cmake "-DPLATFORM=$arch" "-DSTAGE=$stage" -P cmake/package.cmake
    cmake "-DTARGET_NAME=$arch" "-DSTAGE=$stage" -DPYTHON_BIN=python3 -DBUILD_WHEEL=ON "-DPLAT_NAME=$plat" -P cmake/package_python.cmake ;;
 esac
 cp dist/capi/*-"$arch".zip dist/*-"$plat".whl "$base/out/heif"
 exit 0
fi
# Only change the codec flags between builds. Keep ncnn in the same ABI build tree
# and capture each SDK before relinking the core for the next profile.
for profile in standard full; do
  echo "=== $(date -u) $arch $profile ==="
  if [ "$profile" = full ]; then
    py=ON; deps=(deps-libjxl deps-libavif deps-libtiff deps-openjpeg)
  else
    py=OFF; deps=()
  fi
  cmake -S src -B "$build" "${common[@]}" "-DSR_BUILD_PYTHON=$py" "-DPython3_INCLUDE_DIRS=$hdr" "-DSR_CODEC_PROFILE=${profile^^}" -DSR_ENABLE_AVIF_ENCODE=AUTO -DSR_ENABLE_CODEC_AVIF=AUTO -DSR_ENABLE_CODEC_TIFF=AUTO -DSR_ENABLE_CODEC_OPENJPEG=AUTO -DSR_ENABLE_CODEC_JXL=AUTO
  # The dependencies run their own parallel Ninja builds. Serialize the outer
  # ExternalProject targets so the actual concurrency stays close to JOBS.
  cmake --build "$build" --parallel 1 --target deps-libjpeg-turbo deps-libpng deps-libwebp "${deps[@]}"
  cmake --build "$build" --parallel "$CMAKE_BUILD_PARALLEL_LEVEL"
  "$strip" --strip-unneeded "$build/libsr_vulkan_c.so"
  if [[ "$arch" == linux-* ]]; then
    OMP_NUM_THREADS=2 ctest --test-dir "$build" -C Release --timeout 360 --output-on-failure -V
  fi
  cmake "-DPLATFORM=$arch" -P "$build/package_capi.cmake"
  cp dist/capi/*-"$arch"-"$profile".zip "$base/out/main/"
  cp "$build/libsr_vulkan_c.so" "$build/$profile.so"
  if [ "$py" = ON ]; then
    "$strip" --strip-unneeded "$build/sr_vulkan.so"
    wheel="$build/wheel"
    mkdir -p "$wheel/sr_vulkan"
    cp README.md LICENSE THIRD_PARTY_NOTICES.md setup2.py "$wheel/"
    cp sr_vulkan/*.py sr_vulkan/*.pyi sr_vulkan/py.typed "$build/sr_vulkan.so" "$wheel/sr_vulkan/"
    (cd "$wheel"; python3 -B setup2.py bdist_wheel --plat-name="$plat" --dist-dir "$base/out/main")
  fi
done
