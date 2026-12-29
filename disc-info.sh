#!/usr/bin/env bash
set -euo pipefail
root=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -D_DEFAULT_SOURCE -ffp-contract=off -O2 -Wall -Wextra -Werror -I"$root/include" \
    "$root/tools/disc_info.c" "$root/source/"{catalog,report}.c $(sed "s,[^ ]*,$root/source/&.c,g" "$root/source/core.list") -lm -o "$tmp/disc-info"
"$tmp/disc-info" "$@"
