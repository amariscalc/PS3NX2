#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Puts the programs of PSL1GHT into a package:  package_samples.sh <output of build_psl1ght.sh> <PS3NX2 folder>
set -euo pipefail
from=${1:?} out=${2:?}
mkdir -p "$out/homebrew/psl1ght" "$out/licenses"
for file in "$from"/*.self; do
    name=$(basename "$file" .self)
    if [[ -d "$from/disc/$name/PS3_GAME" ]]; then # needs files of its own
        mkdir -p "$out/games/$name"; cp -r "$from/disc/$name/PS3_GAME" "$out/games/$name/"; cp "$file" "$out/games/$name/PS3_GAME/USRDIR/EBOOT.BIN"
    else cp "$file" "$out/homebrew/psl1ght/"; fi
done
for file in "$from"/LICENSE*; do [[ ! -e $file ]] || cp "$file" "$out/licenses/PSL1GHT-$(basename "$file").txt"; done
echo "$(ls "$out/homebrew/psl1ght" | wc -l) PSL1GHT programs"
