#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
docker build -t ps3nx2-guest:040 -f docker/Dockerfile.guest docker
if ! git -C third_party/drako3d apply --reverse --check ../../docs/ampere-trace.patch 2>/dev/null; then
    git -C third_party/drako3d apply ../../docs/ampere-trace.patch
fi
out=release-040/switch/PS3NX2
mkdir -p "$out"
docker run --rm -v "$PWD:/src" -w /src ps3nx2-guest:040 bash -ec '
    out=release-040/switch/PS3NX2
    clang --target=powerpc64-unknown-linux-gnu -mcpu=ppc64 -mabi=elfv2 -O2 \
        -ffreestanding -fno-stack-protector -fno-pic -c tools/guest.c -o /tmp/c.o
    python3 tools/c_guest.py /tmp/c.o "$out/CDEMO.ELF"
    python3 tools/demo.py "$out/BOOT.ELF"
    python3 tools/memory_demo.py "$out/MEMORY.ELF"
    gcc -std=c11 -D_DEFAULT_SOURCE -O2 -Iinclude tests/test_core40.c source/{guest,ppu,ppu_cache,ppu_jit,guest_map,loader,self,elf64,vfs}.c -lm -o /tmp/verify
    /tmp/verify
    /tmp/verify "$out/CDEMO.ELF"
    /tmp/verify "$out/MEMORY.ELF"
'
docker run --rm -v "$PWD:/build/PS3NX2" -w /build/PS3NX2 --entrypoint bash \
    ounce-devkit-ps3nx2:uam2 build-gpu.sh
cp PS3NX2.nro "$out/"
sha256sum "$out"/*
