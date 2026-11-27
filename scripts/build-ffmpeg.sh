#!/usr/bin/env bash
set -euo pipefail
export VSLANG=1033

# Run in MSYS2 with the x64 Visual Studio developer environment inherited.
root="$(cd "$(dirname "$0")/.." && pwd)"
zlib="$root/build/zlib-install"
[ -f "$zlib/lib/z.lib" ] || bash "$root/scripts/build-zlib.sh"

# NASM is required (G0). Prefer the MSYS2 package; do not put /usr/bin ahead of
# MSVC's link.exe — FFmpeg's msvc toolchain calls link.exe by name.
if ! command -v nasm >/dev/null 2>&1; then
    if [ -x /usr/bin/nasm ]; then
        export PATH="/usr/bin:$PATH"
    else
        echo "nasm is required (G0). Install the MSYS2 package 'nasm'." >&2
        exit 1
    fi
fi
nasm -v

nvcodec="$root/build/ffnvcodec-install"
if [ ! -f "$nvcodec/lib/pkgconfig/ffnvcodec.pc" ]; then
    mkdir -p "$nvcodec"
    make -C "$root/native/nv-codec-headers" PREFIX="$(cygpath -m "$nvcodec")" install
fi
# pkg-config no MSYS2 exige caminho POSIX; o `;` do Windows quebra a busca.
export PKG_CONFIG_PATH="$(cygpath -u "$nvcodec/lib/pkgconfig"):${PKG_CONFIG_PATH:-}"

amf_cflags=""
amf_encoders=""
if [ -f "$root/native/amf-headers/AMF/core/Factory.h" ]; then
    amf_cflags="-I$(cygpath -m "$root/native/amf-headers")"
    amf_encoders=",h264_amf"
fi

mkdir -p "$root/build/ffmpeg" "$root/build/ffmpeg-install"
cd "$root/build/ffmpeg"

encoders="png,pcm_s16le,srt,ssa,ass,aac,ac3,eac3,flac,h264_nvenc,h264_mf${amf_encoders}"
filters="buffer,buffersink,select,format,scale,scale_d3d11,null,trim,pad,abuffer,abuffersink,atrim,asetpts,atempo,adelay,anullsrc,aevalsrc,concat,aresample,aformat,surround,apad,alimiter"

configure_flags=(
    --toolchain=msvc --arch=x86_64 --target-os=win64
    --prefix="$(cygpath -m "$root/build/ffmpeg-install")"
    --enable-static --disable-shared --disable-programs
    --disable-doc --disable-network --disable-autodetect
    --disable-avdevice --enable-avfilter --enable-swscale --enable-zlib
    --extra-cflags="-I$(cygpath -m "$zlib/include") -I$(cygpath -m "$nvcodec/include") ${amf_cflags}"
    --extra-ldflags="-LIBPATH:$(cygpath -m "$zlib/lib")"
    --enable-d3d11va
    --enable-hwaccel=h264_d3d11va2
    --enable-hwaccel=hevc_d3d11va2
    --enable-hwaccel=av1_d3d11va2
    --enable-hwaccel=vp9_d3d11va2
    --enable-hwaccel=mpeg2_d3d11va2
    --enable-hwaccel=vc1_d3d11va2
    --enable-hwaccel=wmv3_d3d11va2
    --enable-ffnvcodec --enable-nvenc --enable-mediafoundation
    --disable-filters --enable-filter="${filters}"
    --disable-encoders --enable-encoder="${encoders}"
    --disable-muxers --enable-muxer=wav,srt,ass,ssa,sup,matroska,mp4,ipod,ac3
    --enable-bsf=aac_adtstoasc
    --disable-protocols --enable-protocol=file
)
if [ -n "$amf_encoders" ]; then
    configure_flags+=(--enable-amf)
fi

"$root/native/ffmpeg/configure" "${configure_flags[@]}"
# allfilters.c / allcodecs.c / allformats.c incluem listas geradas. Objetos velhos
# ficam com a lista da fase anterior se so o configure mudar.
rm -f libavfilter/*.o libavfilter/*.d libavcodec/*.o libavcodec/*.d libavformat/*.o libavformat/*.d libavutil/*.o libavutil/*.d
make -r -j "${NUMBER_OF_PROCESSORS:-2}"
make -r install
