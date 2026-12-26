#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -Iinclude source/ppu.c source/elf64.c tests/test_ppu.c -o "$tmp/test_ppu"
"$tmp/test_ppu"
"${CC:-cc}" -std=c11 -Wall -Wextra -Werror -pedantic -O2 -pthread -Iinclude source/platform_probe.c tests/test_platform.c -o "$tmp/test_platform"
"$tmp/test_platform"
