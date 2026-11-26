#!/usr/bin/env bash
set -euo pipefail

# Compila o OpenCV 5.1.0 podado (native/opencv: core, flann, geometry, imgproc) como
# bibliotecas estaticas /MT, sem dependencias externas alem do zlib vendorizado.
# Rode com o ambiente x64 do Visual Studio herdado e cmake no PATH.
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/opencv"
prefix="$root/build/opencv-install"

if [ ! -f "$root/build/zlib-install/lib/z.lib" ]; then
    bash "$root/scripts/build-zlib.sh"
fi
zlib="$root/build/zlib-install"

cmake -S "$root/native/opencv" -B "$build" -G "NMake Makefiles" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$prefix" \
    -DBUILD_LIST=core,flann,geometry,imgproc -DBUILD_SHARED_LIBS=OFF -DBUILD_opencv_world=OFF \
    -DBUILD_opencv_imgproc=ON -DBUILD_WITH_STATIC_CRT=ON \
    -DBUILD_TESTS=OFF -DBUILD_PERF_TESTS=OFF -DBUILD_EXAMPLES=OFF -DBUILD_DOCS=OFF \
    -DBUILD_opencv_apps=OFF -DBUILD_JAVA=OFF -DBUILD_opencv_python3=OFF -DBUILD_PACKAGE=OFF \
    -DWITH_IPP=OFF -DWITH_ITT=OFF -DWITH_OPENCL=OFF -DWITH_EIGEN=OFF -DWITH_LAPACK=OFF \
    -DWITH_TBB=OFF -DWITH_OPENMP=OFF -DWITH_PROTOBUF=OFF -DWITH_ADE=OFF -DWITH_FLATBUFFERS=OFF \
    -DWITH_OPENCL_D3D11_NV=OFF -DWITH_DIRECTX=OFF -DWITH_WIN32UI=OFF -DWITH_OPENEXR=OFF \
    -DWITH_JPEG=OFF -DWITH_PNG=OFF -DWITH_TIFF=OFF -DWITH_WEBP=OFF -DWITH_JASPER=OFF \
    -DWITH_OPENJPEG=OFF -DWITH_FFMPEG=OFF -DWITH_MSMF=OFF -DWITH_DSHOW=OFF \
    -DWITH_HARFBUZZ=OFF -DWITH_FREETYPE=OFF -DOPENCV_ENABLE_NONFREE=OFF \
    -DENABLE_PRECOMPILED_HEADERS=OFF -DOPENCV_GENERATE_PKGCONFIG=OFF \
    -DBUILD_ZLIB=OFF -DZLIB_INCLUDE_DIR="$zlib/include" \
    -DZLIB_LIBRARY_RELEASE="$zlib/lib/z.lib" -DZLIB_LIBRARY="$zlib/lib/z.lib"
cmake --build "$build" --target opencv_core opencv_flann opencv_geometry opencv_imgproc
cmake --install "$build"

# O install coloca as bibliotecas em x64/vcNN/staticlib e com o numero da versao no nome.
# Copia para lib/ com nomes estaveis (opencv_core.lib etc.) para o core-bridge linkar.
mkdir -p "$prefix/lib"
for module in core flann geometry imgproc; do
    found="$(find "$prefix" -name "opencv_${module}[0-9]*.lib" | head -n 1)"
    if [ -z "$found" ]; then
        echo "opencv_${module} library not found under $prefix" >&2
        exit 1
    fi
    cp "$found" "$prefix/lib/opencv_${module}.lib"
done
