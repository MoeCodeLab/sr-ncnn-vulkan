#!/usr/bin/env bash
set -euo pipefail
arch=$1
bash tools/build-target.sh "$arch" heif
bash tools/build-target.sh "$arch" core
if [[ "$arch" == linux-* ]]; then
    cpu=${arch#linux-}
    repaired=$(mktemp -d /work/work/repair.XXXXXX)
    wheel=(out/main/*manylinux*"$cpu".whl)
    auditwheel repair --plat auto --no-update-tags \
        --ldpaths "/usr/$cpu-linux-gnu/lib:/usr/lib/$cpu-linux-gnu:/lib/$cpu-linux-gnu" \
        -w "$repaired" "${wheel[0]}"
    cp "$repaired"/"$(basename "${wheel[0]}")" "${wheel[0]}"
    python3 tools/licenses.py "$cpu"
    bash tools/test-linux.sh "$cpu"
fi
python3 tools/verify.py "$arch"
