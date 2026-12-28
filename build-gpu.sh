#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
make clean
mkdir -p build
if command -v uam2 >/dev/null && [[ ${USE_SHADERS:-1} != 0 ]]; then
    for stage in vert frag; do
        uam2 -s "$stage" -o "build/$stage.dksh" "shaders/triangle.$stage"
        test -s "build/$stage.dksh"
        {
            echo "_Alignas(256) static const unsigned char $stage[] = {"
            od -An -v -tu1 "build/$stage.dksh" | awk '{for(i=1;i<=NF;i++) printf "%s,", $i; print ""}'
            echo '};'
        } >>build/triangle_data.h
    done
    echo "UAM2: shader triangle"
else
    echo "Presentation test only: scissored clears"
fi
make -j4 WITH_DRAKO3D=1 WITH_RPCS3=1
