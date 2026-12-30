#!/usr/bin/env bash
# Runs inside docker/Dockerfile.guest (or any machine with clang, gcc and gcc-powerpc64-linux-gnu):
#   package_guests.sh <PS3NX2 folder> <SPIR-V folder>
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out=${1:?} spirv=${2:?}
work=$(mktemp -d); trap 'rm -rf "$work"' EXIT
export PYTHONDONTWRITEBYTECODE=1
mkdir -p "$out"/{games,homebrew,dev_hdd0,dev_usb000,licenses} "$spirv"
clang --target=powerpc64-unknown-linux-gnu -mcpu=ppc64 -mabi=elfv2 -O2 -ffreestanding -fno-stack-protector -fno-pic -c tools/guest.c -o "$work/c.o"
python3 tools/c_guest.py "$work/c.o" "$out/CDEMO.ELF"
python3 tools/demo.py "$out/BOOT.ELF"
python3 tools/memory_demo.py "$out/MEMORY.ELF"
python3 tools/libc_demo.py "$out/LIBC.ELF"
python3 tools/thread_demo.py "$out/THREADS.ELF"
python3 tools/thread_demo.py "$out/SYNC.ELF" --sync
python3 tools/thread_demo.py "$out/QUEUE.ELF" --queue
python3 tools/display_demo.py "$out/DISPLAY.ELF"
python3 tools/display_demo.py "$out/TRIANGLE.ELF" --triangle
python3 tools/display_demo.py "$out/MESH.ELF" --mesh
for mode in strip fan quads; do python3 tools/display_demo.py "$out/${mode^^}.ELF" --mesh "--$mode"; done
python3 tools/audio_demo.py "$out/AUDIO.ELF"
python3 tools/audio_demo.py "$out/AUDIO8.ELF" eight
python3 tools/display_demo.py "$out/PULSE.ELF" --pulse
python3 tools/wide_demo.py "$out/PULSE.ELF" "$out/WIDE.ELF"
python3 tools/spu_demo.py "$out/SPUDMA.ELF"
python3 tools/spu_demo.py "$out/SPU5.ELF" --multi
python3 tools/spu_demo.py "$out/SPUVEC.ELF" --vector
python3 tools/spu_demo.py "$out/SPUKERN.ELF" --multi --kernel
bash tools/build_labs.sh "$work/labs"
for lab in "$work"/labs/*.elf; do name=$(basename "$lab" .elf); cp "$lab" "$out/$name.ELF"; done
bash tools/build_title.sh "$work/title"
cp "$work/title/title.iso" "$out/games/RuntimeLab.iso"
python3 tools/vfs_demo.py "$out" --imports
python3 tools/iso_fixture.py "$out/games/AuroraLab/PS3_GAME" "$out/games" --demo
sed -n "/^ALTERNATIVE A - MIT License/,$ p" include/stb_image.h > "$out/licenses/stb_image.txt"
cp docs/aurora/*.txt "$out/licenses/"; cp LICENSE "$out/licenses/PS3NX2.txt"
# Nothing is shipped that this very source cannot run.
core=$(sed "s,[^ ]*,source/&.c,g" source/core.list)
gcc -std=c11 -D_DEFAULT_SOURCE -O2 -Iinclude tests/test_labs.c source/report.c $core -lm -pthread -o "$work/labs-test"
"$work/labs-test" "$work"/labs/*.elf
gcc -std=c11 -D_DEFAULT_SOURCE -O2 -Iinclude tests/test_core40.c $core -lm -pthread -o "$work/verify"
for file in CDEMO MEMORY LIBC; do "$work/verify" "$out/$file.ELF"; done
gcc -std=c11 -D_DEFAULT_SOURCE -O2 -Wall -Werror -Iinclude tools/dump_shaders.c $core -lm -pthread -o "$work/dump"
"$work/dump" "$spirv" 45 "$out"/{SHADER,ARENA,PADS,MESH,TRIANGLE,PULSE,WIDE,QUADS,GAMEENGINE,GPUSTRESS,TEXTURELAB,SHADERADVANCED,SPUPARALLEL,AUDIOVIDEO}.ELF
