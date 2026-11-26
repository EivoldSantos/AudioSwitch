# Sequência de implementação e gates

| Fase | Entrega | Gate para avançar |
|---|---|---|
| 0 · Base | Inspeção nativa, CLI, desktop e build comum | Execute probe com arquivo válido e inválido, valide link estático e Windows limpo |
| 1 · Caracterização | Fixtures, snapshots e inventário de flags | Rode o Python e registre baseline reproduzível, incluindo casos sem MKVToolNix |
| 2 · Temporal | Matching OpenCV, âncoras manuais, segmentos | Mostre equivalência de decisões no baseline e correção por edição manual |
| 3 · Faixas | Áudio iterativo, SRT/ASS e passthrough bitmap | Arquivos separados têm duração, mapeamento, idiomas e formatos corretos |
| 4 · Saída | Matroska integrado, fallback, metadados e exportações | Prove preservação, falha recuperável em processo e commit seguro |
| 5 · Jobs | C ABI de jobs, CLI compatível, batch, SQLite e cache | Windows local processa lote, reinicia e recupera sem perder saída |
| 6 · Desktop | Modo simples/pro, player, editor, fila e diagnóstico | Valide dois idiomas e fluxos completos com teclado e mouse |
| 7 · Release | Portátil e instalador offline, licença e CI | Execute a matriz em Windows limpo e arquive a evidência |

## Decisões a fechar por evidência

- **FFmpeg:** matriz de codecs/contêineres liberados e configuração real das libs após migrar filtros e mux. Evidência na fase 3 ou 4.
- **Resample:** o oráculo usa `aresample=resampler=soxr`, que só existe no FFmpeg com `libsoxr`. Ou o build estático inclui `libsoxr` (e a licença do pacote é reavaliada), ou o filtro é trocado e a paridade de áudio recaracterizada. Evidência: achado A1 em `tests/golden/ACHADOS.md`.
- **Matroska:** dependências mínimas, como remover saída fatal e quais caminhos são reentrantes. Se os testes falharem, mantenha a execução Matroska serializada e corrija a integração antes do release.
- **Paridade:** comportamento de intervalos uniformes, seleção automática e limiares nas bordas; registre a saída observada antes de migrar.
- **Preview:** codec/contêiner de proxy, papel do WebView2 e orçamento de disco, validados no mesmo Windows alvo.
- **Portátil:** aceite em Windows com WebView2 disponível. Para uma máquina sem WebView2, documente o instalador offline como caminho suportado.

## Estado de referência

A fase 0 tem código de probe, frontend de inspeção, scripts de build/smoke test e workflow Windows.

**Evidência da fase 0 (build local, Windows 11 x64, MSVC 14.51 / VS Build Tools 18, MSYS2 make 4.4.1):**

| Item do gate | Resultado |
|---|---|
| FFmpeg estático (`scripts/build-ffmpeg.sh`) | Compilou em cerca de 8 min e instalou `avcodec`, `avformat`, `avutil` e `swresample` como `.lib` |
| Link do core C++ e da CLI | `audioswitch-cli.exe` (13 MB) linkado |
| Probe válido | WAV de 1 s em caminho Unicode (`áudio teste.wav`): `ok`, 1 stream `pcm_s16le`, 8000 Hz, `durationSeconds` 1 |
| Probe inválido | Arquivo corrompido: `open_failed`, saída 1. Arquivo ausente: `file_not_found`, saída 1. Diretório: `not_a_file`, saída 1. Sem argumentos: saída 2 |
| Link estático (`scripts/check-static-link.ps1`) | CLI importa só `KERNEL32`, `ntdll`, `bcrypt` e `api-ms-win-core-synch`. Desktop importa só DLLs do sistema. Nenhuma DLL de mídia ou `vcruntime` |
| Desktop (`tauri build`) | `audioswitch.exe` (22 MB) e instalador NSIS offline (290 MB, com WebView2) gerados. O executável abre e só cria o processo filho do WebView2 |
| Windows limpo, rede desligada, instalação offline | **Não verificado.** Exige uma máquina ou VM sem as ferramentas de build. O instalador gerado ainda não foi instalado |
| CI | Workflow atualizado, **ainda não executado** no GitHub |

Correções feitas durante o gate: a pré-validação do caminho no bridge Rust passou a devolver o envelope JSON v1 (antes imprimia texto cru do sistema operacional para arquivo ausente), e `skipLibCheck` foi adicionado ao `tsconfig` do desktop, porque `@tauri-apps/api` 2.12 não passava em `tsc --noEmit`. **Evidência da fase 1 (`tests/characterization`, mesmo Windows 11 x64):**

| Item do gate | Resultado |
|---|---|
| Oráculo fixado | `tests/golden/oracle.lock.json`: hash e commit do AVSync v18.1, Python, FFmpeg full 9.1 com `libsoxr`, MKVToolNix 75.0.0. `capture_oracle.py --check` passa |
| Fixtures determinísticas | 8 cenas de 6 s geradas por `lavfi`, mais variantes de offset, deriva, corte e caminho Unicode. `tests/fixtures/fixtures.lock.json` guarda os hashes e `make_fixtures.py --check` confirma bytes idênticos |
| Inventário de flags | 46 flags extraídas dos parsers reais, 0 diferenças contra a spec 08 (`tests/golden/flags.json`) |
| Matriz do `AVSync.py` | 50 casos em `tests/golden/cases/` (sync, force, uniform, tracks, mux, cache, paths, errors). Cada um grava opções, log normalizado, âncoras, segmentos, CSV, cache, QC e inventário da saída |
| Casos sem MKVToolNix | 4 casos com `PATH` mínimo, mais um caso sem nenhuma ferramenta (`err_no_ffmpeg`). Fallback FFmpeg funciona sem anexo e **falha com anexo** (`sync_offset_nomkv` contra `sync_offset_nomkv_plain`) |
| Batch | 17 cenários de `AVSync_batch.py` em `tests/golden/batch/` (motor stub e dois episódios reais) |
| Reprodutibilidade | Gravação seguida de `--check` limpa, na matriz (50 casos) e no batch (17 cenários), depois de ajustar a normalização para tempos, endereços e barras `tqdm`. Os goldens não têm caminho nem mensagem localizada desta máquina |
| Achados do legado | `tests/golden/ACHADOS.md`: 2 bugs (ponto forçado duplicado, QC com cache hit), falha de mux sem MKVToolNix com anexo, falha em MP4 com legendas, corte não localizado na fixture `foreign_cut` |

Pontos que o gate não cobre: fixtures sintéticas (sem conteúdo real, PGS/VobSub, planos escuros ou silêncio longo) e um único ambiente. O baseline só foi executado neste Windows; a CI do workflow ainda não roda o harness. A decisão sobre FFmpeg precisa incluir `libsoxr` ou trocar o filtro e recaracterizar (achado A1).

As fases seguintes são requisitos planejados.
