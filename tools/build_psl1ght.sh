#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the open PS3 toolchain (ps3toolchain), PSL1GHT and every sample whose libraries are part of them, from
# their own sources and without changes to the programs. The result is a directory with one .self per sample.
#   build_psl1ght.sh <work dir> <out dir>       about 40 minutes on four cores, 6 GB
set -euo pipefail
work=$(mkdir -p "${1:?work directory}" && cd "$1" && pwd) out=$(mkdir -p "${2:?output directory}" && cd "$2" && pwd)
psl1ght=${PSL1GHT_COMMIT:-24c95e3}
export PS3DEV=$work/dev PSL1GHT=$work/dev; export PATH=$PATH:$PS3DEV/bin:$PS3DEV/ppu/bin:$PS3DEV/spu/bin
cd "$work"
[[ -d ps3toolchain ]] || git clone --depth 1 https://github.com/ps3dev/ps3toolchain
[[ -d PSL1GHT/.git ]] || git clone https://github.com/ps3dev/PSL1GHT
git -C PSL1GHT checkout -q "$psl1ght"
if [[ ! -x $PS3DEV/spu/bin/spu-gcc ]]; then (cd ps3toolchain && ./toolchain.sh 1 2 4 5 6); fi
# Some builds of GCC 9.5 for the SPU fill code with nops for dual issue until the MARS modules miss their size limits.
if [[ ! -e $PS3DEV/spu/bin/spu-gcc.real && ${SPU_PLAIN:-0} != 1 ]]; then
    for x in gcc g++; do mv "$PS3DEV/spu/bin/spu-$x" "$PS3DEV/spu/bin/spu-$x.real"
        printf '#!/bin/sh\nexec "$(dirname "$0")/spu-%s.real" "$@" -mdual-nops=0 -fno-modulo-sched -fno-schedule-insns -mno-safe-hints\n' "$x" > "$PS3DEV/spu/bin/spu-$x"; chmod +x "$PS3DEV/spu/bin/spu-$x"; done
fi
cd PSL1GHT
make install-ctrl
for part in tools ppu spu common ppu; do make -C "$part" install || [[ $part == ppu ]]; done   # ppu needs a file of common for its last library
built=0
while read -r makefile; do
    dir=$(dirname "$makefile")
    grep -q '\.self\|TARGET' "$makefile" || continue
    if make -C "$dir" > "$work/sample.log" 2>&1; then :; else echo "not built: ${dir#samples/}: $(grep -m1 'rror\|cannot find' "$work/sample.log" || true)"; fi
    for self in "$dir"/*.fake.self; do
        [[ -e $self ]] || continue
        name=$(basename "$self" .fake.self); [[ $dir != */marsbench/* ]] || name=mars_$(basename "$dir")
        cp "$self" "$out/$name.self"; built=$((built+1))
    done
done < <(find samples -name Makefile | sort)
mkdir -p "$out/disc/prxload/PS3_GAME/USRDIR"; cp samples/sys/prxload/hellomod.*prx "$out/disc/prxload/PS3_GAME/USRDIR/"
cp LICENSE* "$out/" 2>/dev/null || true
echo "$built programs in $out (PSL1GHT $(git rev-parse --short HEAD))"
