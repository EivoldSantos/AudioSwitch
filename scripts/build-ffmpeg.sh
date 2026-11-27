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
# Fase 4: mux Matroska/MP4 no processo, AAC/AC3 para a faixa injetada, m4a/ac3 temporarios.
"$root/native/ffmpeg/configure" \
    --toolchain=msvc --arch=x86_64 --target-os=win64 \
    --prefix="$(cygpath -m "$root/build/ffmpeg-install")" \
    --enable-static --disable-shared --disable-programs \
    --disable-doc --disable-network --disable-autodetect --disable-x86asm \
    --disable-avdevice --enable-avfilter --enable-swscale --enable-zlib \
    --extra-cflags="-I$(cygpath -m "$zlib/include")" \
    --extra-ldflags="-LIBPATH:$(cygpath -m "$zlib/lib")" \
    --disable-filters --enable-filter=buffer,buffersink,select,format,scale,null,trim,pad,abuffer,abuffersink,atrim,asetpts,atempo,adelay,anullsrc,aevalsrc,concat,aresample,aformat,surround,apad,alimiter \
    --disable-encoders --enable-encoder=png,pcm_s16le,srt,ssa,ass,aac,ac3,eac3,flac \
    --disable-muxers --enable-muxer=wav,srt,ass,ssa,sup,matroska,mp4,ipod,ac3 \
    --enable-bsf=aac_adtstoasc \
    --disable-protocols --enable-protocol=file
# allfilters.c / allcodecs.c / allformats.c incluem listas geradas. Objetos velhos
# ficam com a lista da fase anterior se so o configure mudar.
rm -f libavfilter/*.o libavfilter/*.d libavcodec/*.o libavcodec/*.d libavformat/*.o libavformat/*.d
make -r -j "${NUMBER_OF_PROCESSORS:-2}"
make -r install
