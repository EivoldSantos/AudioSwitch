# Avisos de terceiros — AudioSwitch 0.1.0

O produto AudioSwitch é licenciado sob **GPL-2.0-or-later** (`LICENSE` e `COPYING`).
Os componentes abaixo conservam as próprias licenças. Isto não substitui a leitura
dos textos integrais nas árvores vendorizadas.

## No binário (link estático)

| Componente | Licença | Onde está o texto |
|---|---|---|
| FFmpeg (`libav*`, `libswscale`, `libswresample`) | LGPL-2.1-or-later | `native/ffmpeg/LICENSE.md`, `native/ffmpeg/COPYING.LGPLv2.1` |
| OpenCV 5.1.0 (`core`, `flann`, `geometry`, `imgproc`) | Apache-2.0 | `native/opencv/LICENSE` |
| zlib-ng 2.3.3 (modo compat zlib) | zlib | `native/zlib-ng/LICENSE.md` |
| SQLite 3.51.0 (amalgamation) | domínio público | https://sqlite.org/copyright.html |
| nlohmann/json (cabeçalhos) | MIT | `native/mkvtoolnix/lib/nlohmann-json` |
| nv-codec-headers (só cabeçalhos) | MIT | `native/nv-codec-headers` |
| AMD Advanced Media Framework (só cabeçalhos) | MIT | `native/amf-headers/LICENSE.txt` |

O FFmpeg vendorizado **não** é configurado com `--enable-gpl`. Encoders/muxers
usados (AAC nativo, AC3 nativo, PNG, PCM, Matroska, MP4, NVENC/AMF/MF de preview)
permanecem sob LGPL-2.1+. `libdav1d` ainda não entra neste build: AV1 sem GPU
compatível falha com `unsupported_codec`. Nível 3 (OpenCL) não entra neste build.

## Runtime da interface (não linkado no core)

| Componente | Licença |
|---|---|
| Tauri 2 | MIT / Apache-2.0 |
| React 19 | MIT |
| Microsoft Edge WebView2 | licença de software da Microsoft |

O desktop portátil exige WebView2 já presente no Windows. O instalador NSIS
pode provisionar o WebView2 offline.

## Vendorizados no repositório, ausentes do binário

MKVToolNix, libEBML, libMatroska e fmt acompanham o monorepo para caracterização
e cabeçalhos. O mux publicado usa o muxer `matroska` do libavformat. Essas
árvores **não** entram no executável.

Revisões fixadas: `docs/NATIVE_SOURCES.md`.
