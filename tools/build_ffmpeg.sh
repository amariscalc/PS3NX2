#!/usr/bin/env bash
# SPDX-License-Identifier: MIT
# Builds the decoders that cellAdec, cellVdec and cellAtrac use from an official FFmpeg release (LGPL-2.1 or later:
# neither --enable-gpl nor --enable-nonfree is given, and no encoder, format or filter is built).
#   build_ffmpeg.sh switch2 [prefix]     devkitA64 and libounce, prefix third_party/ffmpeg-switch2
#   build_ffmpeg.sh host|aarch64 <prefix>
set -euo pipefail
version=n7.1.1
target=${1:-switch2} root=$(cd "$(dirname "$0")/.." && pwd)
prefix=${2:-$root/third_party/ffmpeg-$target}
work=${FFMPEG_WORK:-$root/build/ffmpeg}
mkdir -p "$work/$target"
[[ -d "$work/FFmpeg-$version" ]] || curl -fsSL "https://codeload.github.com/FFmpeg/FFmpeg/tar.gz/refs/tags/$version" | tar xz -C "$work"
# This release forgets an object when H.264 is built without HEVC.
sed -i 's/^OBJS-$(CONFIG_H264_SEI) .*/OBJS-$(CONFIG_H264_SEI) += h264_sei.o h2645_sei.o aom_film_grain.o/' "$work/FFmpeg-$version/libavcodec/Makefile"
options=(--disable-everything --disable-programs --disable-doc --disable-avformat --disable-avfilter --disable-avdevice --disable-swscale --disable-swresample
    --disable-postproc --disable-network --disable-autodetect --disable-debug --disable-iconv --disable-runtime-cpudetect --disable-pthreads --enable-pic
    --enable-decoder=h264,mpeg2video,mp3float,atrac3,atrac3p,aac,ac3 --enable-parser=h264,mpegvideo,mpegaudio,aac,ac3 --prefix="$prefix")
case $target in
host) options+=(--disable-x86asm);;
aarch64) options+=(--enable-cross-compile --cross-prefix=aarch64-linux-gnu- --arch=aarch64 --target-os=linux);;
switch2)
    : "${DEVKITPRO:?Set DEVKITPRO}"
    nx=$DEVKITPRO/libounce; [[ -d $nx ]] || nx=$DEVKITPRO/libnx
    export PATH=$DEVKITPRO/devkitA64/bin:$PATH
    options+=(--enable-cross-compile --cross-prefix=aarch64-none-elf- --arch=aarch64 --cpu=cortex-a78c --target-os=none
        --extra-cflags="-mtp=soft -fPIE -D__SWITCH__ -ffunction-sections -I$nx/include" --extra-ldflags="-specs=$nx/switch.specs -mtp=soft -fPIE -L$nx/lib" --extra-libs="-lnx -lm");;
*) echo "Unknown target: $target" >&2; exit 1;;
esac
cd "$work/$target"
"$work/FFmpeg-$version/configure" "${options[@]}"
# newlib links sysctl but has no header for it.
[[ $target != switch2 ]] || sed -i 's/HAVE_SYSCTL 1/HAVE_SYSCTL 0/;s/HAVE_SYSCTLBYNAME 1/HAVE_SYSCTLBYNAME 0/' config.h
make -j"$(nproc)" install
cp "$work/FFmpeg-$version/COPYING.LGPLv2.1" "$prefix/"
echo "FFmpeg $version decoders for $target: $prefix"
