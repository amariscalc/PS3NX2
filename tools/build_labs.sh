#!/usr/bin/env bash
# Builds every compiled guest laboratory:  build_labs.sh <out dir>
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")/.."
out=${1:?output directory}
mkdir -p "$out/obj"
lab() { # <NAME> <source> [symbol=file ...]
    bash tools/build_guest.sh "$out/obj" "$@"
    cp "$out/obj/$1.elf" "$out/$1.elf"
}
python3 -B tools/spuasm.py tests/guests/spu_lab.s "$out/obj/spu_lab.bin"
lab CELL tests/guests/cell.c spu_lab="$out/obj/spu_lab.bin"
python3 -B tools/spuasm.py tests/guests/spurs_task.s "$out/obj/spurs_task.bin"
lab SPURS tests/guests/spurs.c spurs_task="$out/obj/spurs_task.bin"
echo "Built $(ls "$out"/*.elf | wc -l) guest laboratories"
