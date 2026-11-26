# AudioSwitch

Primeira fatia do aplicativo Windows x64. A CLI e o desktop compartilham a inspeção de mídia via C ABI e bibliotecas estáticas do FFmpeg. A interface oferece seleção de idioma, seleção de arquivo, arrastar e soltar e descoberta de faixas.

## Build de desenvolvimento

Use Visual Studio Build Tools x64 com C++, CMake 3.21 ou superior, MSYS2 com make, Rust MSVC e Node/npm. Compile a partir de um caminho sem espaços para o configure/Makefile do FFmpeg. Inicie a partir do terminal de desenvolvedor x64. No MSYS2 com o ambiente do Visual Studio herdado, execute `bash scripts/build-ffmpeg.sh`.

No PowerShell, a partir da raiz:

```powershell
$env:AUDIOSWITCH_FFMPEG_PREFIX = Join-Path $PWD 'build/ffmpeg-install'
cargo build --release -p audioswitch-core
pwsh -File scripts/test-probe.ps1 -Cli ./target/release/audioswitch-cli.exe
Set-Location apps/desktop
npm ci
npm exec -- tauri icon icon.svg
npm run tauri build
```

Notas do build local:

- O caminho do repositório não pode ter espaços, nem passar por junction: o Vite mistura o caminho real com o da junction e o build do frontend falha. Clone ou copie o workspace para um caminho curto, como `C:\as-build\repo`.
- Se o CMake não achar a sua versão do Visual Studio, defina `CMAKE_GENERATOR="NMake Makefiles"` no terminal de desenvolvedor x64 antes do `cargo build`.
- `pwsh -File scripts/check-static-link.ps1 -Binary <exe>` falha se o executável importar DLLs de mídia ou do runtime do VC. Rode uma vez por binário.

Uso da CLI: `audioswitch-cli probe caminho-do-arquivo`. A saída bem-formada do core inclui `schemaVersion`, `ok` e o resultado ou erro. O processo retorna 0 para sucesso, 1 para falha de leitura e 2 para uso inválido.

O instalador está configurado para incluir a instalação offline do WebView2. O executável portátil do desktop requer o WebView2 disponível no Windows. O build usa ferramentas de desenvolvimento e dependências npm/Cargo. A inspeção de mídia executa localmente, dentro do processo.

## Escopo atual

O desktop tem a casca das telas da spec 11 (assistente, fila, projetos, histórico, diagnóstico, configurações, licenças) com probe e rascunho locais. As ações que dependem do motor ainda devolvem `not_implemented`. A CI cobre o build Windows e o teste da CLI. Ligar o pipeline à UI, preview, SQLite, shadcn/ui e o empacotamento em Windows limpo continuam pendentes.

O código novo adota GPL-2.0-or-later. Cada componente de terceiros mantém seus próprios avisos e licenças. Uma distribuição pública exige revisão da configuração de build e dos fontes correspondentes.
