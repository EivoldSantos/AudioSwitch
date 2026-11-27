# Fontes nativos

| Componente | Origem | Revisão do checkout |
|---|---|---|
| FFmpeg | https://github.com/FFmpeg/FFmpeg | `17de9f85972c89b5dd81378bea7b80b67b3af7f0` |
| MKVToolNix | https://codeberg.org/mbunkus/mkvtoolnix | `749dea4c263627af8a9768d8af2a7d5718983c54` |
| libEBML | https://github.com/Matroska-Org/libebml | `3c0b5b827f237fc6a816b0dace2f56d746f502ff` |
| libMatroska | https://github.com/Matroska-Org/libmatroska | `05422799359d13347352c51e937c4aa96a78bc9c` |
| fmt | https://github.com/fmtlib/fmt | `407c905e45ad75fc29bf0f9bb7c5c2fd3475976f` |
| OpenCV 5.1.0 (podado) | https://github.com/opencv/opencv | `e4f78fbcf1a773fbed69e14500e8b734963eb585` |
| zlib-ng 2.3.3 (modo zlib compat) | https://github.com/zlib-ng/zlib-ng | `12731092979c6d07f42da27da673a9f6c7b13586` |
| SQLite 3.51.0 (amalgamation) | https://sqlite.org/2025/sqlite-amalgamation-3510000.zip | `3.51.0` (`SQLITE_VERSION_NUMBER` 3051000) |
| nv-codec-headers | https://github.com/FFmpeg/nv-codec-headers | `n13.0.19.0` (`e844e5b26f46bb77479f063029595293aa8f812d`) |
| AMF public headers | https://github.com/GPUOpen-LibrariesAndSDKs/AMF | cabeçalhos em `native/amf-headers` (MIT) |

Os fontes foram copiados dos checkouts locais sem os metadados Git. O build atual usa as bibliotecas do FFmpeg e os cabeçalhos nlohmann/json que já acompanham o MKVToolNix. O mux Matroska da fase 4 usa o muxer `matroska` do libavformat (in-process); libEBML/libMatroska/fmt e o `mkvmerge` (Qt) não entram no binário.

## OpenCV podado (`native/opencv`)

Mantém só `core`, `flann`, `geometry` e `imgproc` (o `imgproc` exige os outros dois), mais `cmake/`, `include/`, `platforms/` e os `3rdparty` que o `core` referencia. As pastas `doc/` e `docs_sphinx/` foram trocadas por `CMakeLists.txt` vazios, porque o CMake raiz as inclui. Build: `scripts/build-opencv.sh` (estático, `/MT`, sem IPP, OpenCL, TBB, codecs ou FFmpeg). O `matchTemplate`, o `resize` com `INTER_AREA` e o Canny do legado vêm daqui.

## zlib-ng (`native/zlib-ng`)

O FFmpeg usado como oráculo (gyan full 9.1) comprime PNG com zlib-ng, e o legado desempata quadros parecidos pelo tamanho do PNG em disco. Por isso o encoder PNG do FFmpeg vendorizado usa zlib-ng em modo de compatibilidade (`scripts/build-zlib.sh`), compartilhado com o OpenCV. Foram removidos `test/` e `doc/`. O oráculo usa uma revisão do zlib-ng mais nova que a tag 2.3.3 (reporta `1.3.2.zlib-ng`, e 2.3.3 reporta `1.3.1.zlib-ng`), então os bytes do PNG diferem em até cerca de 8% (medido em `visual_parity.py`).

## SQLite amalgamation (`native/sqlite`)

A fila de jobs da fase 5 usa SQLite 3.51.0 amalgamado (`sqlite3.c` + `sqlite3.h`), compilado no core com `SQLITE_THREADSAFE=1` e `SQLITE_OMIT_LOAD_EXTENSION`, runtime `/MT`. Não entra `rusqlite` nem DLL. Arquivos pickle do legado são ignorados; o cache de matching é JSON versionado.
