# Build, dependências e distribuição

## Build no Windows x64

Use CMake para compilar o core, MSVC x64 para bibliotecas nativas, Cargo para o bridge e Tauri, e npm para os assets do frontend. O script FFmpeg usa Make dentro do MSYS2 com ambiente MSVC herdado. Para o build local, leia o [README](../../README.md). Preserve a mesma arquitetura e configuração de CRT entre objetos vinculados ao core. O pipeline de inspeção usa configuração reduzida. Habilite demuxers, muxers, encoders, filtros e bibliotecas adicionais conforme as fases e registre os flags em CI.

## Política de fontes

- FFmpeg, MKVToolNix, OpenCV e componentes nativos usados devem ficar em versões fixadas. Registre procedência, revisão, patches, opções de build, licenças e arquivos gerados. [Inventário atual](../NATIVE_SOURCES.md)
- Mantenha `Cargo.lock` e `package-lock.json`. Preparação do ambiente pode obter dependências de build. O build de release deve consumir fontes e dependências já resolvidos, com versões verificáveis.
- Separe material do código próprio, componentes vendorizados e resultados gerados. Registre licenças das árvores agregadas e revise a compatibilidade das opções de FFmpeg/MKVToolNix e demais bibliotecas antes de publicar artefatos combinados.
- A intenção de licença do AudioSwitch é GPL-2.0-or-later. Inclua fontes correspondentes, instruções de compilação e avisos em cada release.

## Artefatos

| Artefato | Conteúdo e requisitos |
|---|---|
| Desktop portátil | Executável da aplicação e material de licença. Depende do WebView2 disponível no Windows |
| Instalador offline | Aplicação e provisionamento offline do WebView2 quando necessário |
| CLI portátil | Binário do mesmo core com interface de terminal, sem dependência de WebView2 |
| Fontes e integridade | Revisão, fontes correspondentes, checksums, inventário e instruções de build |

O desktop usa os processos internos do WebView2 necessários ao Tauri. O requisito de processo é para o motor de mídia. A aplicação não extrai nem inicia ffmpeg, ffprobe, mkvmerge, mkvpropedit, Python ou Node para processar arquivos.

## Gates de CI e release

1. Configure e compile Windows x64 com dependências fixadas. Execute testes do core e smoke test da CLI.
2. Verifique build do frontend, bridge, runtime Tauri e empacotamento. Faça install offline e teste portátil.
3. Valide em Windows limpo e com rede desligada, PATH sem ferramentas de processamento e meios de coletar quais processos e módulos foram carregados.
4. Verifique abertura, execução, exportação e ausência de DLLs de mídia distribuídas à parte. Registre exceções legítimas de plataforma.
5. Gere versão e hashes a partir do mesmo build, revise licença e arquive evidência de aceite.
