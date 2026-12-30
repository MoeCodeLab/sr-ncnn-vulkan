# Build on amd64 Linux. All supported targets use a single host toolchain image.
ARG BASE_IMAGE=ubuntu:22.04
FROM ${BASE_IMAGE}
ARG DEBIAN_FRONTEND=noninteractive
ARG PORTS_MIRROR=https://ports.ubuntu.com/ubuntu-ports
RUN apt-get -o Acquire::Retries=3 update && apt-get install -y --no-install-recommends \
    build-essential ca-certificates curl cmake ninja-build nasm perl \
    gcc-aarch64-linux-gnu g++-aarch64-linux-gnu qemu-user \
    python3-dev python3-pip python3-wheel binutils unzip zip file && \
    python3 -m pip install --no-cache-dir setuptools==75.9.1 wheel==0.45.1 \
        auditwheel==6.8.2 patchelf==0.19.3.0
# Resolve arm64 headers and the test interpreter from the same signed Ubuntu suite.
RUN dpkg --add-architecture arm64 && \
    printf 'deb [arch=arm64] %s jammy main\ndeb [arch=arm64] %s jammy-updates main\n' \
        "$PORTS_MIRROR" "$PORTS_MIRROR" >/tmp/ports.list && \
    mkdir -p /opt/sr/arm && cd /opt/sr/arm && \
    apt-get -o Dir::Etc::SourceList=/tmp/ports.list -o Dir::Etc::SourceParts=- update && \
    apt-get -o Dir::Etc::SourceList=/tmp/ports.list -o Dir::Etc::SourceParts=- download \
        libpython3.10-dev:arm64 python3.10-minimal:arm64 libpython3.10-minimal:arm64 \
        libpython3.10-stdlib:arm64 libexpat1:arm64 libbz2-1.0:arm64 libffi8:arm64 \
        liblzma5:arm64 zlib1g:arm64 libssl3:arm64 && \
    for pkg in *.deb; do dpkg-deb -x "$pkg" root || exit 1; done
WORKDIR /work
