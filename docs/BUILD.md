# Como compilar o AudioSwitch (fonte correspondente)

Windows x64. O runtime **não** precisa de Python, Node, FFmpeg.exe, mkvmerge nem WebView2 no CLI. O desktop usa o WebView2 do Windows.

## Ferramentas

- Visual Studio Build Tools x64 (C++, CMake ≥ 3.21)
- MSYS2 com `make` e `diffutils`
- Rust MSVC (`rustup`)
- Node 22 e npm
- Caminho **sem espaços** (o configure do FFmpeg falha com espaços; junctions também atrapalham o Vite)

## Bibliotecas estáticas

No terminal de desenvolvedor x64, com o ambiente MSVC herdado no MSYS2:

```bash
bash scripts/build-zlib.sh
bash scripts/build-ffmpeg.sh
bash scripts/build-opencv.sh
```

Prefixos esperados: `build/zlib-install`, `build/ffmpeg-install`, `build/opencv-install`. Revisões: `docs/NATIVE_SOURCES.md`.

## Core, CLI e testes unitários

```powershell
$env:AUDIOSWITCH_FFMPEG_PREFIX = Join-Path $PWD "build/ffmpeg-install"
$env:CMAKE_GENERATOR = "NMake Makefiles"
cargo build --locked --release -p audioswitch-core
pwsh -File scripts/test-probe.ps1 -Cli ./target/release/audioswitch-cli.exe
pwsh -File scripts/check-static-link.ps1 -Binary ./target/release/audioswitch-cli.exe

cmake -S core -B build/core-tests -G "NMake Makefiles" -DCMAKE_BUILD_TYPE=Release -DAUDIOSWITCH_BUILD_TESTS=ON
cmake --build build/core-tests --target audioswitch_temporal_tests audioswitch_tracks_tests audioswitch_mux_tests audioswitch_jobs_tests
./build/core-tests/audioswitch_temporal_tests.exe
./build/core-tests/audioswitch_tracks_tests.exe
./build/core-tests/audioswitch_mux_tests.exe
./build/core-tests/audioswitch_jobs_tests.exe
```

## Desktop e instalador

```powershell
$env:AUDIOSWITCH_FFMPEG_PREFIX = Join-Path $PWD "build/ffmpeg-install"
Set-Location apps/desktop
npm ci
npm exec -- tauri icon icon.svg
Set-Location ../..
pwsh -File scripts/sync-bundle-legal.ps1
Set-Location apps/desktop
npm run tauri build
Set-Location ../..
pwsh -File scripts/check-static-link.ps1 -Binary ./target/release/audioswitch.exe
```

O NSIS (`target/release/bundle/nsis/`) inclui o instalador offline do WebView2. O `.exe` solto em `target/release/audioswitch.exe` é a forma portátil (WebView2 já instalado no sistema).

## Pacote de release

```powershell
pwsh -File scripts/package-release.ps1
pwsh -File scripts/check-release-layout.ps1
```

Saída em `dist/release/`: zip portátil, zip da CLI, instalador (se o NSIS existir), `SHA256SUMS.txt` e os avisos `LICENSE` / `COPYING` / `NOTICE.md`.
