#!/usr/bin/env bash
# Run on an x86_64 Linux host with both repositories and submodules checked out.
set -euo pipefail
scripts="$(cd "$(dirname "$0")" && pwd)"
main="$(cd "$scripts/../.." && pwd)"
heif="$(cd "${HEIF_ROOT:-$main/../sr-vulkan-plugin-heif}" && pwd)"
root="${BUILD_ROOT:-$main/build_capi/docker}"
image="${BUILD_IMAGE:-sr-vulkan-build:jammy}"
if [ "$#" = 0 ]; then
    set -- linux-x86_64 linux-aarch64 android-arm64-v8a android-armeabi-v7a android-x86_64
fi
need_ndk=0
for name in "$@"; do
    case "$name" in
        linux-x86_64|linux-aarch64) ;;
        android-arm64-v8a|android-armeabi-v7a|android-x86_64) need_ndk=1 ;;
        *) echo "Unknown platform: $name" >&2; exit 2 ;;
    esac
done
mkdir -p "$root/in" "$root/work" "$root/out/main" "$root/out/heif" "$root/logs"
root="$(cd "$root" && pwd)"
docker build -t "$image" --build-arg "BASE_IMAGE=${BASE_IMAGE:-ubuntu:22.04}" --build-arg "PORTS_MIRROR=${PORTS_MIRROR:-https://ports.ubuntu.com/ubuntu-ports}" "$scripts"
opts=(--rm --user "$(id -u):$(id -g)" -e HOME=/tmp -e JOBS="${JOBS:-6}" -v "$root:/work" -v "$scripts:/work/tools:ro")
if [ "$need_ndk" = 1 ]; then
    docker run "${opts[@]}" "$image" bash tools/android.sh
fi
# Snapshot only build inputs. The original source trees remain untouched.
mkdir -p "$root/src/main" "$root/src/heif"
(
    cd "$main"
    files=(src cmake include sr_vulkan test/capi test/0.jpg
           README.md LICENSE THIRD_PARTY_NOTICES.md setup2.py VulkanSDK/Include VulkanSDK/linux)
    if [ -f models/waifu2x/models-cunet/scale2.0x_model.param ]; then
        files+=(models/waifu2x/models-cunet/scale2.0x_model.*)
    fi
    tar --exclude=.git --exclude=__pycache__ --exclude='sr_vulkan/*.so' --exclude='sr_vulkan/*.pyd' \
        -cf - "${files[@]}"
) | tar -xf - -C "$root/src/main"
(
    cd "$heif"
    tar --exclude=.git --exclude=__pycache__ --exclude=_libs --exclude=licenses -cf - \
        CMakeLists.txt third_party cmake build_capi_*.sh sr_vulkan_plugin_heif tests \
        setup.py setup2.py pyproject.toml README*.md LICENSE THIRD_PARTY_LICENSES
) | tar -xf - -C "$root/src/heif"
for name in "$@"; do
    echo "Building $name"
    docker run "${opts[@]}" --network none "$image" bash tools/release.sh "$name" 2>&1 | tee "$root/logs/$name.log"
    mkdir -p "$main/dist/bundles"
    cp "$root/out/$name.bundle" "$main/dist/bundles/sr-vulkan-3.3.0-$name.zip"
done
echo "Outputs: $root/out/{main,heif} and $main/dist/bundles/"
