#!/usr/bin/env bash
# Compiles SPIR-V modules to DKSH with the uam2 command:  compile_shaders.sh <dir with .spv> <out dir>
# Copy the results to sdmc:/switch/PS3NX2/shaders. Modules that fail are listed; their draws use the software backend.
set -euo pipefail
in=${1:?SPIR-V directory} out=${2:?output directory}
mkdir -p "$out"
good=0 bad=0
shopt -s nullglob
for file in "$in"/*.vert.spv "$in"/*.frag.spv; do
    name=$(basename "$file" .spv) stage=${file%.spv}; stage=${stage##*.}
    if uam2 -s "$stage" -o "$out/${name%.*}.dksh.tmp" "$file" && [[ -s "$out/${name%.*}.dksh.tmp" ]]; then
        mv "$out/${name%.*}.dksh.tmp" "$out/${name%.*}.dksh"; good=$((good+1))
    else rm -f "$out/${name%.*}.dksh.tmp"; echo "FAILED: $name" >&2; bad=$((bad+1)); fi
done
echo "Shaders: $good compiled, $bad failed"
[[ $good -gt 0 || $bad -eq 0 ]]
