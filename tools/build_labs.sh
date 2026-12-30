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
python3 -B tools/spuasm.py --raw tests/guests/job.s "$out/obj/job.bin"
lab SPURSJOBS tests/guests/jobs.c job="$out/obj/job.bin"
lab SAVEDATA tests/guests/savedata.c
python3 -B tools/picture.py "$out/obj/picture.png"
lab FILESYSTEM tests/guests/files.c picture_png="$out/obj/picture.png" picture_jpg=tests/guests/picture.jpg
python3 -B tools/trophy_pack.py "$out/obj/picture.png" "$out/obj/trophy.trp"
lab TROPHIES tests/guests/trophies.c pack="$out/obj/trophy.trp"
lab BENCH tests/guests/bench.c
lab MEMSTRESS tests/guests/memory.c
lab SHADER tests/guests/shader.c
python3 -B tools/spuasm.py tests/guests/physics.s "$out/obj/physics.bin"
lab ARENA tests/guests/demo.c physics="$out/obj/physics.bin"
lab GAMEENGINE tests/guests/engine.c job="$out/obj/job.bin"
python3 -B tools/spuasm.py tests/guests/crunch.s "$out/obj/crunch.bin"
lab SPUPARALLEL tests/guests/parallel.c crunch="$out/obj/crunch.bin"
lab DMATEST tests/guests/transfers.c crunch="$out/obj/crunch.bin"
lab MULTICORE tests/guests/multicore.c crunch="$out/obj/crunch.bin"
lab PPUOPT tests/guests/ppuopt.c
lab TEXTURELAB tests/guests/textures.c
lab SHADERADVANCED tests/guests/shaders.c
lab GPUSTRESS tests/guests/gpustress.c
lab AUDIOVIDEO tests/guests/av.c
lab MEMORYPRESSURE tests/guests/pressure.c crunch="$out/obj/crunch.bin"
lab AUDIOSYNC tests/guests/audio.c
lab LIBRARIES tests/guests/library.c
lab MODULES tests/guests/modules.c
lab PPULANES tests/guests/lanes.c
lab PADS tests/guests/pad.c
echo "Built $(ls "$out"/*.elf | wc -l) guest laboratories"
