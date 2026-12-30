#!/usr/bin/env bash
# Fetch once and verify on each build. Extract only headers from the Python targets.
set -euo pipefail
cd /work/in
fetch() {
    local hash="$1" url="$2" dst="$3"
    if [ ! -f "$dst" ]; then
        curl -fSL --retry 4 -o "$dst.part" "$url"
        echo "$hash  $dst.part" | sha256sum -c -
        mv "$dst.part" "$dst"
    else
        echo "$hash  $dst" | sha256sum -c -
    fi
}
fetch 601246087a682d1944e1e16dd85bc6e49560fe8b6d61255be2829178c8ed15d9 \
    https://dl.google.com/android/repository/android-ndk-r27d-linux.zip ndk.zip
if [ ! -f android-ndk-r27d/.sr-ready ]; then
    unzip -oq ndk.zip
    touch android-ndk-r27d/.sr-ready
fi
for abi in arm64-v8a armeabi-v7a x86_64; do
    case "$abi" in
        arm64-v8a) hash=b92651286e61d3e72b8fcb23289d6a2eb243b9c2b8ee7bde9a350f8923e481a1 ;;
        armeabi-v7a) hash=49b297ab1943891c374e81bb605d421309afa40208d9cd4433171b34864b6b3c ;;
        x86_64) hash=269d92bd0982e3cc4df36114ee73481d311c0cdef4e3b7ca9d44c856bdf0ad01 ;;
    esac
    pkg=target-3.11.14-0-$abi.zip
    fetch "$hash" "https://repo.maven.apache.org/maven2/com/chaquo/python/target/3.11.14-0/$pkg" "$pkg"
    unzip -oq "$pkg" 'include/*' -d "py-$abi"
done
