<p align="center">
  <img src="docs/assets/logo.svg" width="96" height="96" alt="AudioSwitch">
</p>

<h1 align="center">AudioSwitch</h1>

<p align="center">
  <strong>Sincroniza o áudio e as legendas de uma edição à linha do tempo de outra.</strong><br>
  Windows x64 · 100% local · GPL-2.0-or-later
</p>

<p align="center">
  <a href="https://github.com/EivoldSantos/AudioSwitch/releases"><img alt="versão" src="https://img.shields.io/badge/versão-0.1.0-8b5cf6"></a>
  <img alt="Windows x64" src="https://img.shields.io/badge/Windows-x64-0078D4?logo=windows&logoColor=white">
  <img alt="offline" src="https://img.shields.io/badge/offline-sem%20nuvem-1b1821">
  <img alt="licença" src="https://img.shields.io/badge/licença-GPL--2.0--or--later-blue">
</p>

<p align="center">
  <a href="#o-que-ele-faz">O que faz</a>
  · <a href="#como-funciona">Como funciona</a>
  · <a href="#baixar">Baixar</a>
  · <a href="#usar">Usar</a>
  · <a href="#compilar">Compilar</a>
</p>

---

Você tem dois arquivos do mesmo filme ou episódio. Um tem a **imagem** que você quer manter. O outro tem a **dublagem**, a faixa original ou as **legendas** que você quer aproveitar. O AudioSwitch alinha essas faixas ao vídeo de referência e grava um MKV novo no seu computador.

Nada sobe para a nuvem. O FFmpeg e o OpenCV vão **dentro** do executável: não precisa de `ffmpeg.exe`, Python, Node nem MKVToolNix instalados.

> 🇺🇸 **English:** AudioSwitch is a Windows desktop app (and CLI) that syncs the audio and subtitle tracks of one release of a movie or episode to the video timeline of another, using visual scene matching, and writes a new MKV. Everything runs locally; FFmpeg and OpenCV are bundled.

## O que ele faz

| Você escolhe | Ele entrega |
|---|---|
| **Referência** — a imagem / o corte final | O vídeo dessa edição, intacto |
| **Estrangeiro** — a versão com as faixas novas | Áudio e legendas no tempo da referência |
| Destino local | Um MKV (prioridade) pronto para assistir |

Casos típicos: colocar a dublagem numa encode melhor, juntar legendas de outra edição, ou realinhar um recorte que mudou de duração.

Há dois jeitos de seguir depois da configuração:

- **Analisar** — roda as análises, abre o diagnóstico e deixa você conferir a sincronia no player antes de finalizar.
- **Enfileirar** — processa sozinho até o arquivo final, sem pausar para revisão.

O modo **Simples** ou **Profissional** aparece só em *Saída e opções*: esconde ou mostra controles avançados daquela etapa, sem mudar o resto do app.

## Como funciona

```mermaid
flowchart LR
  R["Referência<br>imagem final"] --> M["Matching visual"]
  E["Estrangeiro<br>áudio e legendas"] --> M
  M --> S["Âncoras e segmentos"]
  S --> A["Áudio e legendas<br>no tempo da referência"]
  R --> X["Mux"]
  A --> X
  X --> O["MKV de saída"]
```

1. **Inspeciona** os dois vídeos (duração, codecs, faixas, idiomas).
2. **Compara cenas** da referência com as do estrangeiro e marca âncoras no tempo.
3. **Corta e ajusta** o áudio (e as legendas) para caber na linha do tempo da referência.
4. **Monta** o arquivo final: vídeo da referência + faixas novas sincronizadas.
5. Opcionalmente converte faixas estéreo para **surround 5.1** (E-AC-3, AC-3, AAC ou FLAC).

Lote: aponte duas pastas e o app emparelha episódios `SxxExx`. A fila mostra o progresso de cada job e agrupa o lote.

CLI e desktop usam o **mesmo motor** C++.

## Stack

| Camada | Tecnologias |
|---|---|
| Motor | C++ (CMake), FFmpeg e OpenCV compilados junto |
| Ponte | Rust (`core-bridge`), que também gera a CLI `audioswitch-cli` |
| Desktop | Tauri 2, React 19 e TypeScript (`apps/desktop`), testes com Vitest |
| CI | GitHub Actions (build Windows) |

## Baixar

A [release 0.1.0](https://github.com/EivoldSantos/AudioSwitch/releases/tag/v0.1.0) traz:

| Pacote | Para quem | Precisa de |
|---|---|---|
| `AudioSwitch-0.1.0-windows-x64-portable.zip` | Uso no dia a dia | [WebView2](https://developer.microsoft.com/microsoft-edge/webview2/) (já vem no Windows 11 e na maioria dos 10) |
| `AudioSwitch-0.1.0-windows-x64-cli.zip` | Scripts e automação | Só o Windows x64 |
| Instalador NSIS | Instalação clássica | Incluso na release quando o bundle NSIS foi gerado |

O runtime **não** inicia `ffmpeg.exe`, `ffprobe`, `mkvmerge`, Python nem Node.

## Usar

**Desktop**

1. Novo trabalho → solte a referência e o estrangeiro.
2. Confira as faixas de diagnóstico e as do arquivo final (idioma ISO 639-2 e nome são opcionais).
3. Em *Saída e opções*, escolha o destino e, se quiser, o upmix 5.1.
4. **Analisar** para revisar, ou **Enfileirar** para ir até o fim.

**CLI**

```text
audioswitch-cli probe  filme.mkv
audioswitch-cli sync   referencia.mkv  estrangeiro.mkv  saida.mkv
audioswitch-cli batch  pasta-ref  pasta-estr  pasta-saida
```

A CLI fala JSON (`schemaVersion`, `ok`). Código 0 = sucesso, 1 = falha de leitura, 2 = uso inválido.

## Compilar

Instruções completas: [`docs/BUILD.md`](docs/BUILD.md). Resumo num terminal de desenvolvedor x64, **caminho sem espaços**:

```powershell
bash scripts/build-ffmpeg.sh
bash scripts/build-opencv.sh
$env:AUDIOSWITCH_FFMPEG_PREFIX = Join-Path $PWD "build/ffmpeg-install"
$env:CMAKE_GENERATOR = "NMake Makefiles"
cargo build --locked --release -p audioswitch-core
Set-Location apps/desktop
npm ci
npm run tauri build
Set-Location ../..
pwsh -File scripts/package-release.ps1
```

Especificação do produto, pipeline e interface: [`docs/spec/README.md`](docs/spec/README.md). Fontes nativos vendorizados: [`docs/NATIVE_SOURCES.md`](docs/NATIVE_SOURCES.md).

## O que fica de fora

Sem login, sem nuvem, sem editor de vídeo completo e sem reescrita genérica de codecs. A plataforma desta versão é **Windows x64**. MKV tem prioridade; outros contêineres seguem o que o mux interno aguentar.

## Licença

**GPL-2.0-or-later.** Textos em [`LICENSE`](LICENSE), [`COPYING`](COPYING), [`legal/NOTICE.md`](legal/NOTICE.md) e [`legal/SOURCE.txt`](legal/SOURCE.txt). A tela *Licenças* do desktop lista o que entra no binário (FFmpeg LGPL, OpenCV, zlib-ng, SQLite).
