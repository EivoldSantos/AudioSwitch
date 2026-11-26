#!/usr/bin/env bash
set -euo pipefail
export VSLANG=1033

# Run in MSYS2 with the x64 Visual Studio developer environment inherited.
root="$(cd "$(dirname "$0")/.." && pwd)"
mkdir -p "$root/build/ffmpeg" "$root/build/ffmpeg-install"
cd "$root/build/ffmpeg"
"$root/native/ffmpeg/configure" \
    --toolchain=msvc --arch=x86_64 --target-os=win64 \
    --prefix="$(cygpath -m "$root/build/ffmpeg-install")" \
    --enable-static --disable-shared --disable-programs \
    --disable-doc --disable-network --disable-autodetect --disable-x86asm \
    --disable-avdevice --disable-avfilter --disable-swscale \
    --disable-encoders --disable-muxers --disable-protocols --enable-protocol=file
make -r -j "${NUMBER_OF_PROCESSORS:-2}"
make -r install
