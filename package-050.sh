#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
docker build -t ps3nx2-guest:040 -f docker/Dockerfile.guest docker
if ! git -C third_party/drako3d apply --reverse --check ../../docs/ampere-trace.patch 2>/dev/null; then
    git -C third_party/drako3d apply ../../docs/ampere-trace.patch
fi
out=release-050/switch/PS3NX2
mkdir -p "$out"
docker run --rm -v "$PWD:/src" -w /src ps3nx2-guest:040 bash -ec '
    out=release-050/switch/PS3NX2
    clang --target=powerpc64-unknown-linux-gnu -mcpu=ppc64 -mabi=elfv2 -O2 \
        -ffreestanding -fno-stack-protector -fno-pic -c tools/guest.c -o /tmp/c.o
    python3 tools/c_guest.py /tmp/c.o "$out/CDEMO.ELF"
    python3 tools/demo.py "$out/BOOT.ELF"
    python3 tools/memory_demo.py "$out/MEMORY.ELF"
    python3 tools/libc_demo.py "$out/LIBC.ELF"
    python3 tools/thread_demo.py "$out/THREADS.ELF"
    python3 tools/display_demo.py "$out/DISPLAY.ELF"
    python3 tools/display_demo.py "$out/TRIANGLE.ELF" --triangle
    python3 -B tools/display_demo.py "$out/MESH.ELF" --mesh
    for mode in strip fan quads; do
        python3 -B tools/display_demo.py "$out/${mode^^}.ELF" --mesh "--$mode"
    done
    python3 tools/audio_demo.py "$out/AUDIO.ELF"
    python3 tools/audio_demo.py "$out/AUDIO8.ELF" eight
    python3 tools/thread_demo.py "$out/SYNC.ELF" --sync
    python3 tools/thread_demo.py "$out/QUEUE.ELF" --queue
    python3 -B tools/display_demo.py "$out/PULSE.ELF" --pulse
    python3 tools/wide_demo.py "$out/PULSE.ELF" "$out/WIDE.ELF"
    python3 tools/spu_demo.py "$out/SPUDMA.ELF"
    python3 tools/spu_demo.py "$out/SPU5.ELF" --multi
    python3 tools/spu_demo.py "$out/SPUVEC.ELF" --vector
    python3 tools/spu_demo.py "$out/SPUKERN.ELF" --multi --kernel
    gcc -std=c11 -D_DEFAULT_SOURCE -O2 -Iinclude tests/test_core40.c source/{guest,ppu,ppu_cache,ppu_jit,guest_map,loader,self,elf64,vfs}.c -lm -o /tmp/verify
    /tmp/verify
    /tmp/verify "$out/CDEMO.ELF"
    /tmp/verify "$out/MEMORY.ELF"
    mkdir -p "$out/games"
    bash tools/build_title.sh /tmp/title
    cp /tmp/title/title.iso "$out/games/RuntimeLab.iso"
'
docker run --rm -v "$PWD:/build/PS3NX2" -w /build/PS3NX2 --entrypoint bash \
    ounce-devkit-ps3nx2:uam2 build-gpu.sh
cp PS3NX2.nro "$out/"
mkdir -p "$out/homebrew" "$out/dev_hdd0" "$out/dev_usb000"
python3 tools/vfs_demo.py "$out" --imports
python3 tools/iso_fixture.py "$out/games/AuroraLab/PS3_GAME" "$out/games" --demo
find "$out" -type f -print0 | xargs -0 sha256sum
mkdir -p "$out/licenses"; sed -n "/^ALTERNATIVE A - MIT License/,$ p" include/stb_image.h > "$out/licenses/stb_image.txt"; cp docs/aurora/*.txt "$out/licenses/"
