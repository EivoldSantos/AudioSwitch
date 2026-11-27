# AudioSwitch

Aplicativo Windows x64 que sincroniza faixas de áudio e legendas de uma edição à linha do tempo de outra. O core C++ é estático (FFmpeg, OpenCV, SQLite). A CLI e o desktop Tauri compartilham o mesmo motor. Licença: **GPL-2.0-or-later**.

As fases 0–6 da [sequência](docs/spec/15-sequencia-de-implementacao.md) estão implementadas (probe, caracterização, matching, faixas, mux, jobs e UI). A fase 7 empacota portátil, instalador NSIS, avisos e CI; o aceite em Windows limpo ainda precisa ser arquivado (`docs/RELEASE.md`).

## Artefatos

| Pacote | Requisito |
|---|---|
| Desktop portátil (`AudioSwitch.exe`) | WebView2 já disponível no Windows |
| Instalador NSIS | Pode provisionar o WebView2 offline |
| CLI (`audioswitch-cli.exe`) | Nenhum WebView2 |

O runtime **não** inicia `ffmpeg.exe`, `ffprobe`, `mkvmerge`, Python nem Node.

## Build

Instruções completas (fonte correspondente): [`docs/BUILD.md`](docs/BUILD.md). Resumo:

```powershell
# terminal de desenvolvedor x64; caminho sem espaços
bash scripts/build-ffmpeg.sh
bash scripts/build-opencv.sh
$env:AUDIOSWITCH_FFMPEG_PREFIX = Join-Path $PWD "build/ffmpeg-install"
$env:CMAKE_GENERATOR = "NMake Makefiles"
cargo build --locked --release -p audioswitch-core
pwsh -File scripts/test-probe.ps1 -Cli ./target/release/audioswitch-cli.exe
Set-Location apps/desktop
npm ci
npm exec -- tauri icon icon.svg
Set-Location ../..
pwsh -File scripts/sync-bundle-legal.ps1
Set-Location apps/desktop
npm run tauri build
Set-Location ../..
pwsh -File scripts/package-release.ps1
pwsh -File scripts/check-release-layout.ps1
```

CLI: `audioswitch-cli probe caminho`. Envelope JSON com `schemaVersion` e `ok`. Código 0 sucesso, 1 falha de leitura, 2 uso inválido.

## Licenças

`LICENSE` (GPL-2), `COPYING` (or-later), `legal/NOTICE.md` e `legal/SOURCE.txt`. Inventário de revisões: `docs/NATIVE_SOURCES.md`. A tela Licenças do desktop lista o que entra no binário.
