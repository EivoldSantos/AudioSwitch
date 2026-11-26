#!/usr/bin/env bash
set -euo pipefail
export VSLANG=1033

# Run in MSYS2 with the x64 Visual Studio developer environment inherited.
root="$(cd "$(dirname "$0")/.." && pwd)"
zlib="$root/build/zlib-install"
[ -f "$zlib/lib/z.lib" ] || bash "$root/scripts/build-zlib.sh"
mkdir -p "$root/build/ffmpeg" "$root/build/ffmpeg-install"
cd "$root/build/ffmpeg"
# avfilter/swscale: detecao de cena (select) e conversao de pixel. Filtros e encoders sao uma
# lista fechada: select, format, scale e null, mais o encoder PNG (o legado mede o tamanho do PNG).
"$root/native/ffmpeg/configure" \
    --toolchain=msvc --arch=x86_64 --target-os=win64 \
    --prefix="$(cygpath -m "$root/build/ffmpeg-install")" \
    --enable-static --disable-shared --disable-programs \
    --disable-doc --disable-network --disable-autodetect --disable-x86asm \
    --disable-avdevice --enable-avfilter --enable-swscale --enable-zlib \
    --extra-cflags="-I$(cygpath -m "$zlib/include")" \
    --extra-ldflags="-LIBPATH:$(cygpath -m "$zlib/lib")" \
    --disable-filters --enable-filter=buffer,buffersink,select,format,scale,null,trim,pad \
    --disable-encoders --enable-encoder=png \
    --disable-muxers --disable-protocols --enable-protocol=file
make -r -j "${NUMBER_OF_PROCESSORS:-2}"
make -r install
