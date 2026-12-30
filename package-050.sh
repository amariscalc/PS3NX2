#!/usr/bin/env bash
# Builds the installable package: demos, laboratories, shaders, NRO, manifest and ZIP.
#   GUEST_ONLY=1   programs only, when the console toolchain is not at hand. The ZIP says so in its name
#   GPU_IMAGE=...  container with devkitA64, libounce and uam2
# Everything is staged in a fresh directory, so any failure leaves the last package alone and nothing half made.
set -euo pipefail
cd "$(dirname "$0")"
trap 'echo "package-050.sh: stopped at line $LINENO, nothing was published" >&2' ERR
version=$(sed -n 's/^APP_VERSION := //p' Makefile)
commit=$(git rev-parse --short=12 HEAD)
dirty=$(git status --porcelain --untracked-files=no --ignore-submodules=all)
gpu_image=${GPU_IMAGE:-ounce-devkit-ps3nx2:uam2} guest_image=ps3nx2-guest:050
guest_only=${GUEST_ONLY:-0}
[[ -n $version ]] || { echo "No version in Makefile" >&2; exit 1; }
for module in rpcs3 drako3d; do
    [[ $guest_only == 1 || -n $(ls -A "third_party/$module" 2>/dev/null) ]] || { echo "Run: git submodule update --init third_party/$module" >&2; exit 1; }
done
stage=release-050/.stage # not under build/, which "make clean" removes
rm -rf "$stage"
out=$stage/switch/PS3NX2
mkdir -p "$out" "$stage/spirv"
docker build -t "$guest_image" -f docker/Dockerfile.guest docker
docker run --rm --user "$(id -u):$(id -g)" -e HOME=/tmp -v "$PWD:/src" -w /src "$guest_image" bash tools/package_guests.sh "$out" "$stage/spirv"
# Programs of PSL1GHT, built by tools/build_psl1ght.sh. They are optional: their toolchain takes 40 minutes.
samples=${PSL1GHT_SAMPLES:-third_party/psl1ght-samples}
if compgen -G "$samples/*.self" >/dev/null; then bash tools/package_samples.sh "$samples" "$out"; else echo "No PSL1GHT samples in $samples: packaging without them" >&2; fi
if [[ $guest_only != 1 ]]; then
    if ! git -C third_party/drako3d apply --reverse --check ../../docs/ampere-trace.patch 2>/dev/null; then
        git -C third_party/drako3d apply ../../docs/ampere-trace.patch
    fi
    rm -f PS3NX2.nro PS3NX2.elf
    docker run --rm -e COMMIT="$commit" -e WITH_FFMPEG="${WITH_FFMPEG:-1}" -v "$PWD:/build/PS3NX2" -w /build/PS3NX2 --entrypoint bash "$gpu_image" -ec '
        if [[ ${WITH_FFMPEG:-1} == 1 && ! -f third_party/ffmpeg-switch2/lib/libavcodec.a ]]; then
            bash tools/build_ffmpeg.sh switch2 || echo "FFmpeg was not built: cellAdec and cellVdec will answer that no decoder exists" >&2
        fi
        [[ ! -f third_party/ffmpeg-switch2/COPYING.LGPLv2.1 ]] || cp third_party/ffmpeg-switch2/COPYING.LGPLv2.1 "$1/switch/PS3NX2/licenses/FFmpeg-LGPL-2.1.txt"
        bash build-gpu.sh $([[ -f third_party/uam2/build-switch2/source/libuam2rt.a ]] && echo WITH_UAM2=1)
        bash tools/compile_shaders.sh "$1/spirv" "$1/switch/PS3NX2/shaders"
        chown -R --reference=Makefile "$1" build PS3NX2.nro PS3NX2.elf' - "$stage"
    # The NRO magic sits at 0x10. A file from an older build cannot get here: it was removed above.
    [[ -s PS3NX2.nro && $(dd if=PS3NX2.nro bs=1 skip=16 count=4 2>/dev/null) == NRO0 ]] || { echo "No valid NRO was produced" >&2; exit 1; }
    grep -aq "$version" PS3NX2.nro || { echo "The NRO does not carry version $version" >&2; exit 1; }
    cp PS3NX2.nro "$out/"
fi
suffix=; [[ $guest_only == 1 ]] && suffix=-programs-only
python3 tools/manifest.py "$stage" "$version" "$commit" "${dirty:+modified}" "$gpu_image" "release-050/PS3NX2-$version$suffix.zip"
rm -rf release-050/switch
mv "$stage/switch" release-050/switch
rm -rf "$stage"
echo "Package: release-050/PS3NX2-$version$suffix.zip"
