#!/usr/bin/env bash
set -euo pipefail
arch=$1
root=/work
dir="$(mktemp -d "$root/work/check-linux-$arch.XXXXXX")"
mkdir -p "$dir/site"
export OMP_NUM_THREADS=2

for whl in out/{main,heif}/*manylinux*"$arch".whl; do
    auditwheel show "$whl" > "$dir/$(basename "$whl").audit"
    head -5 "$dir/$(basename "$whl").audit"
    head -5 "$dir/$(basename "$whl").audit" | grep -q "\"manylinux_2_35_$arch\""
    unzip -oq "$whl" -d "$dir/site"
done
readelf -d "$dir/site/sr_vulkan/sr_vulkan.so" | grep -E 'NEEDED|RPATH|RUNPATH'
if [ "$arch" = aarch64 ]; then
    cc=aarch64-linux-gnu-gcc
    run=(qemu-aarch64 -L /usr/aarch64-linux-gnu)
    a=/opt/sr/arm/root
    py=("${run[@]}" -E "LD_LIBRARY_PATH=$a/usr/lib/aarch64-linux-gnu:$a/lib/aarch64-linux-gnu" -E "PYTHONHOME=$a/usr" "$a/usr/bin/python3.10")
else
    cc=gcc; run=(); py=(python3)
fi
for profile in standard full; do
  d="$dir/$profile"; mkdir -p "$d"
  unzip -oq out/main/*linux-"$arch"-"$profile".zip -d "$d"
  unzip -oq out/heif/*linux-"$arch".zip -d "$d/plugin"
  cp "$d/plugin/lib/"lib*.so.* "$d/lib/"
  "$cc" src/heif/tests/test_native.c -I"$d/include" -L"$d/lib" -lsr_vulkan_c '-Wl,-rpath,$ORIGIN/lib' -o "$d/consumer"
  "${run[@]}" "$d/consumer" src/heif/third_party/libheif/examples/example.heic
  "${run[@]}" "$d/consumer" src/heif/third_party/libheif/examples/example.heic "$d/lib/libheif.so.1"
done
cd "$dir"; export PYTHONPATH="$dir/site"
"${py[@]}" -B -c 'import platform,sr_vulkan as s,sr_vulkan_plugin_heif as h;print(platform.machine(),s.__file__,h.__file__,s.getHeifVersion());assert s.hasHeifPlugin()'
"${py[@]}" -B /work/src/heif/tests/test_heif_plugin.py
"${py[@]}" -B - <<'PY'
from pathlib import Path
import sr_vulkan as sr
jpg=Path('/work/src/main/test/0.jpg').read_bytes()
for fmt in ('png','webp','gif','jxl','avif','tiff','jp2'):
    out=sr.convert(jpg,fmt,width=64,height=64)
    assert out['errorCode']=='ok' and out['data'],(fmt,out['errorCode'])
    raw=sr.decodeRaw(out['data'],pixelFormat='rgba')
    assert len(raw['data'])==64*64*4, fmt
    print(fmt, len(out['data']), 'OK')
PY
