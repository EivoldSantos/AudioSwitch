#!/usr/bin/env bash
set -euo pipefail
export VSLANG=1033

# Run in MSYS2 with the x64 Visual Studio developer environment inherited.
root="$(cd "$(dirname "$0")/.." && pwd)"
zlib="$root/build/zlib-install"
[ -f "$zlib/lib/z.lib" ] || bash "$root/scripts/build-zlib.sh"
mkdir -p "$root/build/ffmpeg" "$root/build/ffmpeg-install"
cd "$root/build/ffmpeg"
# Fase 2: select/format/scale/pad e encoder PNG. Fase 3: atempo/atrim, WAV PCM e muxers
# de legenda (SRT/ASS/SUP). Resample interno e libswresample (achado A1: sem libsoxr).
"$root/native/ffmpeg/configure" \
    --toolchain=msvc --arch=x86_64 --target-os=win64 \
    --prefix="$(cygpath -m "$root/build/ffmpeg-install")" \
    --enable-static --disable-shared --disable-programs \
    --disable-doc --disable-network --disable-autodetect --disable-x86asm \
    --disable-avdevice --enable-avfilter --enable-swscale --enable-zlib \
    --extra-cflags="-I$(cygpath -m "$zlib/include")" \
    --extra-ldflags="-LIBPATH:$(cygpath -m "$zlib/lib")" \
    --disable-filters --enable-filter=buffer,buffersink,select,format,scale,null,trim,pad,abuffer,abuffersink,atrim,asetpts,atempo,adelay,anullsrc,aevalsrc,concat,aresample,aformat \
    --disable-encoders --enable-encoder=png,pcm_s16le,srt,ssa,ass \
    --disable-muxers --enable-muxer=wav,srt,ass,ssa,sup \
    --disable-protocols --enable-protocol=file
# allfilters.c inclui filter_list.c; trim.c gera vf_trim e af_atrim. Objetos velhos
# ficam com a lista da fase 2 se so o configure mudar.
rm -f libavfilter/*.o libavfilter/*.d
make -r -j "${NUMBER_OF_PROCESSORS:-2}"
make -r install
