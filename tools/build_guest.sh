#!/usr/bin/env bash
# Builds a compiled guest laboratory:  build_guest.sh <out dir> <name> <source.c> [symbol=binary ...]
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out=$1 name=$2 source=$3; shift 3
cc=${PPC_CC:-powerpc64-linux-gnu-gcc}
mkdir -p "$out"
flags=(-m64 -mbig -mabi=elfv1 -mcpu=cell -maltivec -O2 -ffreestanding -fno-pic -fno-pie -mcmodel=small
       -fno-stack-protector -fno-asynchronous-unwind-tables -fno-builtin -fno-tree-loop-distribute-patterns
       -ftls-model=local-exec -mno-string -ffp-contract=off -Wall -Werror -Wno-unused-function -Itests/guests -Itests/title)
objects=()
"$cc" "${flags[@]}" -c "$source" -o "$out/$name.o"; objects+=("$out/$name.o")
for item in "$@"; do
    sym=${item%%=*} file=${item#*=}
    printf '.section .rodata\n.balign 128\n.globl %s\n%s: .incbin "%s"\n9:\n.balign 4\n.globl %s_size\n%s_size: .long 9b-%s\n' \
        "$sym" "$sym" "$(realpath "$file")" "$sym" "$sym" "$sym" > "$out/$sym.S"
    "$cc" "${flags[@]}" -c "$out/$sym.S" -o "$out/$sym.bin.o"; objects+=("$out/$sym.bin.o")
done
mapfile -t undefined < <("${cc%gcc}nm" -u "$out/$name.o" | awk '{print $2}' | sed 's/^\.//' | sort -u)
python3 -B tools/ps3_link.py guest "$out" "$name" sys_initialize_tls sys_process_exit "${undefined[@]}"
"$cc" "${flags[@]}" -c "$out/$name.crt.S" -o "$out/$name.crt.o"
"$cc" -m64 -mbig -mabi=elfv1 -nostdlib -static -no-pie -Wl,-T,"$out/guest.ld",--no-warn-rwx-segments,--build-id=none \
    "$out/$name.crt.o" "${objects[@]}" -o "$out/$name.raw"
python3 -B tools/ps3_link.py link "$out/$name.raw" "$out/$name.elf"
