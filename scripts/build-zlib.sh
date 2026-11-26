#!/usr/bin/env bash
set -euo pipefail

# Compila o zlib-ng vendorizado (native/zlib-ng) no modo de compatibilidade com zlib, como biblioteca
# estatica /MT. FFmpeg (encoder PNG) e OpenCV (core) usam esta mesma copia para nao duplicar simbolos.
#
# Por que zlib-ng: o FFmpeg usado como oraculo (gyan full 9.1) comprime PNG com zlib-ng. O legado decide
# entre quadros parecidos pelo tamanho do PNG em disco, entao o tamanho precisa vir do mesmo compressor.
# Rode com o ambiente x64 do Visual Studio herdado e cmake no PATH.
root="$(cd "$(dirname "$0")/.." && pwd)"
build="$root/build/zlib"
prefix="$root/build/zlib-install"
rm -rf "$build"
cmake -S "$root/native/zlib-ng" -B "$build" -G "NMake Makefiles" \
    -DCMAKE_BUILD_TYPE=Release -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded \
    -DCMAKE_INSTALL_PREFIX="$prefix" -DZLIB_COMPAT=ON -DBUILD_TESTING=OFF -DWITH_GTEST=OFF
cmake --build "$build"
cmake --install "$build"
# O configure do FFmpeg procura -lz, que no MSVC resolve para z.lib.
mkdir -p "$prefix/lib"
cp "$prefix/lib/zlibstatic.lib" "$prefix/lib/z.lib"
# So a biblioteca estatica interessa; o instalador tambem copia a DLL e o import lib.
rm -f "$prefix/bin/zlib1.dll" "$prefix/lib/zlib.lib"
