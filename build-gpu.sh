#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
case "${USE_SHADERS:-1}" in
    1) command -v uam2 || { echo "Missing uam2. Build docker/ first or explicitly set USE_SHADERS=0 for bars." >&2; exit 1; };;
    0) ;;
    *) echo "USE_SHADERS must be 0 or 1" >&2; exit 1;;
esac
make clean
mkdir -p build
if [[ ${USE_SHADERS:-1} == 1 ]]; then
    for stage in vert frag; do
        uam2 -s "$stage" -o "build/$stage.dksh" "shaders/triangle.$stage"
    done
    python3 shaders/pack.py
    echo "UAM2: shader triangle"
else
    echo "Presentation test only: scissored clears"
fi
make -j4 WITH_DRAKO3D=1 WITH_RPCS3=1 ${COMMIT:+COMMIT="$COMMIT"} "$@"
if [[ ${USE_SHADERS:-1} == 1 ]]; then
    python3 - <<'PY'
from pathlib import Path
elf = Path("PS3NX2.elf").read_bytes()
for stage in ("vert", "frag"):
    if Path(f"build/{stage}.dksh").read_bytes() not in elf:
        raise SystemExit(f"Missing embedded {stage} in ELF")
print("Both UAM2 modules embedded in ELF")
PY
fi
