#!/usr/bin/env bash
# Builds the compiled integration title and packs it as ELF, SELF and ISO.
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out=${1:?output directory}
cc=${PPC_CC:-powerpc64-linux-gnu-gcc}
mkdir -p "$out/disc/PS3_GAME/USRDIR"
flags=(-m64 -mbig -mabi=elfv1 -mcpu=cell -maltivec -O2 -ffreestanding -fno-pic -fno-pie -mcmodel=small
       -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin -fno-tree-loop-distribute-patterns
       -ftls-model=local-exec -mno-string -ffp-contract=off -Wall -Itests/title)
python3 -B tools/ps3_link.py stubs "$out"
"$cc" "${flags[@]}" -c tests/title/title.c -o "$out/title.o"
"$cc" "${flags[@]}" -c "$out/title.S" -o "$out/title_crt.o"
"$cc" "${flags[@]}" -c tests/title/module.c -o "$out/module.o"
"$cc" "${flags[@]}" -c "$out/module.S" -o "$out/module_crt.o"
"$cc" -m64 -mbig -mabi=elfv1 -nostdlib -static -no-pie -Wl,-T,"$out/title.ld",--no-warn-rwx-segments,--build-id=none \
    "$out/title_crt.o" "$out/title.o" -o "$out/title.raw"
"$cc" -m64 -mbig -mabi=elfv1 -nostdlib -static -no-pie -Wl,-T,"$out/module.ld",--no-warn-rwx-segments,--build-id=none,--emit-relocs \
    "$out/module_crt.o" "$out/module.o" -o "$out/module.raw"
python3 -B tools/ps3_link.py pack "$out"
