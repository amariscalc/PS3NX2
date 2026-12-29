#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "${BASH_SOURCE[0]}")"
if [[ -n "${DEVKITPRO:-}" && -f "$DEVKITPRO/libounce/switch2_rules" ]]; then
  make -j"$(nproc)" "$@"
elif command -v docker >/dev/null 2>&1; then
  docker run --rm -v "$PWD:/build/PS3NX2" -w /build/PS3NX2 "${PS3NX2_DOCKER_IMAGE:-ounce-devkit}" make -j4 "$@"
else
  echo 'Missing devkitPro/libounce toolchain and Docker' >&2
  exit 1
fi
