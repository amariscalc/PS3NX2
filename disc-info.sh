#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -ffp-contract=off -O2 -Wall -Wextra -Werror -I"$root/include" \
    "$root/tools/disc_info.c" "$root/source/"{catalog,guest,report,ppu,ppu_cache,ppu_jit,guest_map,loader,self,vfs,elf64}.c -lm -o "$tmp/disc-info"
"$tmp/disc-info" "$@"
