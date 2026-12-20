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
| 8 · Remixagem | Etapa `remix` no core, aba Remixagem e opção no sync ([spec 16](16-remixagem.md)) | Cumpra o gate da spec 16, inclusive o app sem o pacote de modelos |

## Decisões a fechar por evidência

- **FFmpeg:** **fechado na fase 4.** Muxers `matroska`/`mp4`/`ipod`/`ac3`/`wav`/`srt`/`ass`/`sup`, encoders `aac`/`ac3`/`pcm_s16le`/`png`. Sem `libsoxr`. `scripts/build-ffmpeg.sh` recompila `libavfilter`/`libavcodec`/`libavformat` quando as listas mudam.
- **Resample:** **fechado na fase 3.** O nativo usa `libswresample` (sem `libsoxr`). Limites de silêncio batem com o golden soxr quando o WAV vem do oráculo; a duração do WAV sincronizado coincide com a medida do oráculo (achado A1).
- **Matroska:** **fechado na fase 4.** O mux é libavformat no processo (sem `mkvmerge.exe` e sem Qt). Erros viram envelope JSON; a seção é serializada por mutex. Anexos, capítulos e flags sobrevivem ao teste de reentrância. UIDs/tags do mkvmerge não são reproduzidos.
- **Paridade:** comportamento de intervalos uniformes, seleção automática e limiares nas bordas; registre a saída observada antes de migrar.
- **Preview:** codec/contêiner de proxy, papel do WebView2 e orçamento de disco, validados no mesmo Windows alvo.
- **Portátil:** aceite em Windows com WebView2 disponível. Para uma máquina sem WebView2, documente o instalador offline como caminho suportado.
- **Remixagem:** modelo de separação (licença dos pesos, ONNX, qualidade, VRAM), DirectML ou Windows ML, e a exceção de `DirectML.dll` no gate de link estático. Ver [spec 16](16-remixagem.md).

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

**Evidência da fase 2, parte 1 (lógica temporal pura):**

| Item | Resultado |
|---|---|
| Módulo nativo | `core/src/temporal.cpp`: gramática de pontos forçados, filtros de duração mínima e diferença máxima, segmentos e CSV. ABI C: `as_compute_segments`, `as_validate_anchors`, `as_parse_force_points`. CLI: `segments`, `validate-anchors`, `force-points` |
| Testes unitários | `core/tests/temporal_tests.cpp`, executáveis sem FFmpeg (`AUDIOSWITCH_BUILD_TESTS=ON`), no workflow Windows |
| Paridade da segmentação | 34 casos do baseline reproduzem o CSV do legado linha a linha, com as mesmas contagens de âncoras, segmentos e descartes. Inclui offset, deriva, corte, mínimo de segmento, ponto forçado somado, `--force_sync_only` e o bug do segmento de 0 s (política `legacy`) |
| Gramática de pontos forçados | 331 entradas (fixas e aleatórias) com os mesmos pontos e as mesmas mensagens de aviso que `parse_force_sync_points` |
| Correção por edição manual | No `sync_cut`, em que o legado não acha o corte e estica 12 s até o fim com fator 0,83, dois pontos manuais nas bordas do corte levam os 3 trechos fora dele ao fator 1. Ponto manual conflitante é bloqueado com os índices (`invalid_anchors`) |
| Política `project` | Ponto manual tem prioridade; candidato automático conflitante vira rejeição `conflicts_with_manual` e o segmento de 0 s do legado não ocorre. É diferença deliberada do legado, com teste próprio |

**Evidência da fase 2, parte 2 (matching visual nativo):**

| Item | Resultado |
|---|---|
| Módulo nativo | `core/src/scene.cpp` (grafo libavfilter `buffer → select(scene) → format` com scaler `bicubic` e encoder PNG do FFmpeg), `core/src/visual.cpp` (redimensionamento `INTER_AREA`, `matchTemplate`, pHash com reamostragem LANCZOS do Pillow e DCT, anchor-and-follow, modo preciso, filtro de similaridade com a semântica do dicionário Python, filtro temporal). ABI C: `as_find_anchors`, `as_scene_frames`. CLI: `find-anchors`, `scene-frames` |
| Dependências | FFmpeg com `avfilter`/`swscale`/encoder PNG, OpenCV 5.1.0 podado e zlib-ng estáticos (`scripts/build-*.sh`, `docs/NATIVE_SOURCES.md`). Os checks de importação estática do binário continuam passando |
| Paridade de quadros | `tests/characterization/visual_parity.py`: em 4 vídeos, 2 limiares de cena, `--match_keep_aspect` e um vídeo de 10 bits, a quantidade de cenas, os tempos, o cinza 640×360 (CRC-32) e o pHash são idênticos ao oráculo |
| Paridade de âncoras | 36 casos do baseline (incluindo `sync_precise`, `sync_keep_aspect`, `sync_similarity_off`, `sync_scene_threshold`, pontos forçados) produzem as mesmas âncoras do estágio visual do oráculo, e 34 CSVs de segmentos saem iguais ao baseline |
| Condição da paridade | O oráculo roda com `-cpuflags 0`. O swscale com SIMD arredonda o RGB de forma diferente por CPU, e os goldens foram gerados com SIMD. O nativo é determinístico e igual ao caminho em C. Por isso as âncoras gravadas nos goldens divergem em detalhe (ex.: `sync_offset` 23 → 22 âncoras), mas a decisão final (CSV) coincide (achados T16 e T17) |
| Limites conhecidos | Tamanho do PNG (desempate do filtro de similaridade) difere até ~8% do oráculo, que usa zlib-ng de revisão mais nova. Quadros do estrangeiro no matching por cena ficam em memória (o legado usa cache LRU em disco). `argsort` do numpy não é estável, e o nativo usa ordenação estável em empates exatos de distância. Não replica a regra de `-fps_mode vfr` que descarta quadros com tempo repetido |
| Amostragem uniforme | `core/src/grab.cpp` (seek `-ss`, `ts_offset`, `trim=starti=0`, scale+pad 854×480) e `core/src/uniform.cpp` (gate de qualidade, recorte central, interpolação por partes, 5 candidatos, ±45 s, piso monotônico). ABI: `as_grab_frame`, `as_uniform_samples`; `as_find_anchors` encadeia o estágio quando `uniformInterval > 0`. CLI: `grab-frame`, `uniform-samples` |
| Paridade uniforme | `visual_parity.py --uniform-only`: os 3 casos `uniform_10s`, `uniform_aspect` e `uniform_cut` produzem as mesmas âncoras do oráculo com `-cpuflags 0` (tempos a 1 ns) e os 3 CSVs de segmentos coincidem com o baseline. 10 grabs isolados (scale+pad) têm o mesmo CRC-32 do cinza |
| Limites de áudio 8 kHz | O estágio uniforme do legado extrai WAV a 8 kHz mono (soxr) só para interpolar. Esses limites estão em `audio_bounds.json` (`quick`); a segmentação continua usando os 48 kHz (achado T19) |
| Flags de aspecto | `--uniform_ref_aspect_ratio` / `--uniform_foreign_aspect_ratio` não mudam o filtro: o legado sempre faz scale+pad para 854×480. O caso `uniform_aspect` só altera recorte, limiar e gate de qualidade (achado T20) |

O gate da fase 2 está fechado: matching por cena, amostragem uniforme e correção por edição manual têm paridade com o baseline.

**Evidência da fase 3 (faixas: áudio iterativo, SRT/ASS, passthrough bitmap):**

| Item | Resultado |
|---|---|
| Módulo nativo | `core/src/subtitles.cpp` (parse/write SRT e ASS, `adjust_subtitle_timing`, bitmap passthrough), `tracks.cpp` (`foreign_tracks` all/primary/índices e fallback de idioma), `wav.cpp` (limites dBFS no PCM s16le), `audio.cpp` (decode+swr, atempo iterativo, concat, `adelay` em ms). ABI: `as_remap_subtitles`, `as_audio_bounds`, `as_select_tracks`, `as_extract_audio`, `as_sync_audio`, `as_extract_subtitles`. CLI com os mesmos verbos |
| FFmpeg | Filtros `abuffer`/`atempo`/`atrim`/`adelay`/…, encoder `pcm_s16le`, muxers `wav`/`srt`/`ass`/`sup`. Sem `libsoxr` (A1). `scripts/build-ffmpeg.sh` recompila `libavfilter/*.o` quando a lista de filtros muda |
| Testes unitários | `audioswitch_tracks_tests`: SRT, ASS com vírgulas e tags, descarte na borda, passthrough bitmap, `--foreign_tracks 2,9`, limites WAV sintéticos, laco `next_atempo` |
| Paridade de legendas | `tracks_parity.py --subs-only`: 71 streams SRT/ASS (incluindo Unicode e ASS com vírgulas) geram o mesmo arquivo que o oráculo, com os mesmos descartes |
| Paridade de faixas | 5 casos `tracks_*` / `stream_idx_explicit` / `lang_not_found`: idiomas `por`/`spa`, aviso do índice 9, fallback de idioma |
| Paridade de limites | 12 medições a −40/−30 dB nos WAV soxr do oráculo: `startSample`/`endSample` idênticos a `audio_bounds.json` |
| Paridade de áudio | 37 casos: WAV 48 kHz estéreo; duração concatenada a ≤5 ms da medida do oráculo; atraso truncado a milissegundos como `adelay` |
| Bitmap | Codecs PGS/VobSub classificados como passthrough (sem retiming). Fixtures sintéticas não incluem `.sup`; a cópia do payload está coberta no unitário |

O gate da fase 3 está fechado: arquivos separados de áudio e legenda têm duração, mapeamento, idiomas e formatos corretos.

**Evidência da fase 4 (saída: mux, metadados, commit atômico):**

| Item | Resultado |
|---|---|
| Módulo nativo | `core/src/commit.cpp` (staging no mesmo volume, `MoveFileEx` com colisão/`overwrite`, destino bloqueado), `mux.cpp` (encode AAC/AC3, remux libavformat, capítulos, anexos com SHA-256, `cleanTrackNames`, extração pós-mux). ABI: `as_mux`, `as_publish`, `as_extract_synced`. CLI: `mux`, `publish`, `extract-synced` |
| FFmpeg | Muxers `matroska`/`mp4`/`ipod`/`ac3`; encoders `aac`/`ac3`; BSF `aac_adtstoasc`. Rota única in-process (`route: libavformat`). Sem spawn de `mkvmerge.exe`/`ffmpeg.exe` |
| Testes unitários | `audioswitch_mux_tests`: publicação nova, colisão sem autorização (destino intacto), replace autorizado, staging ausente |
| Paridade | `mux_parity.py`: prefixo copiado da ref (h264+aac eng), faixa `por` aac/ac3/`pcm_s16le`, 4 capítulos com títulos, anexo `attachment.ttf` com o mesmo SHA-256 do golden `sync_offset`, títulos originais preservados, `cleanTrackNames` zera títulos |
| Reentrância | `verifyReentrancy` muxa duas vezes no mesmo processo (mutex); inventários iguais |
| Falha recuperável | WAV ausente devolve `encode_failed`/`mux_failed` e o mux seguinte no mesmo CLI conclui |
| Commit | Destino existente sem `overwrite` → `output_exists`; com `overwrite` substitui. Staging `*.as-tmp.mkv` no mesmo diretório |
| Contêiner incompatível | MP4 + SRT → `incompatible_container` (S3), sem abortar o processo |
| Extração | `extract-synced` grava o sidecar da faixa injetada (`*.por.m4a`) |
| Link estático | CLI continua importando só `KERNEL32`, `ntdll`, `bcrypt` e `api-ms-win-core-synch` |

O gate da fase 4 está fechado: preservação (capítulos, anexo, ordem, idiomas), falha recuperável em processo e commit seguro. O código do mkvmerge (Qt) não foi ligado; a rota Matroska é o muxer do libavformat, que neste baseline **preserva o anexo** (o fallback FFmpeg do oráculo falha, S2).

**Casca da fase 6 (6a · UI sem o motor):** as telas da spec 11 existiam com stubs `not_implemented`. A 6b liga esses comandos ao motor.

**Evidência da fase 5 (jobs: ABI, CLI compatível, lote, SQLite e cache):**

| Item | Resultado |
|---|---|
| Módulo nativo | `core/src/config.cpp` (JobConfig camelCase), `pairing.cpp` (SxxExx, primeira ocorrência, maiúsculo, duplicata fatal), `cache.cpp` (JSON, SHA-256, ignora pickle), `store.cpp` (SQLite amalgamation 3.51.0), `job.cpp` (probe→faixas→WAV→matching/cache→segmentos→sync→legendas→mux). ABI: `as_job_run`, `as_batch_scan`, `as_batch_run`, `as_store_open`, `as_job_status`. CLI: `sync`, `batch`, `job`, `batch-scan` |
| Testes unitários | `audioswitch_jobs_tests`: pareamento contra os nomes dos goldens de lote, SHA-256 conhecido, cache hit/miss, SQLite converte `rendering` sem arquivo em `interrupted` e `publishing` com saída em `completed` |
| Pareamento | `jobs_parity.py` pairing: `pair_basic`, `code_formats`, `unmatched_both`, `files_without_code`, `extension_filter`, duplicatas e diretório ausente |
| Skip / engine | Saída existente não é reescrita. `--engine` imprime aviso de migração e não inicia Python |
| Job real | `sync` com `ref_plain` + `foreign_offset` publica Matroska com faixa `por`; a segunda execução reusa o cache JSON |
| Recuperação | `store-open` após reinício marca job in-flight sem arquivo como `interrupted` e com arquivo publicado como `completed` |
| Link estático | CLI continua importando só `KERNEL32`, `ntdll`, `bcrypt` e `api-ms-win-core-synch` |

O gate da fase 5 está fechado: Windows local processa lote, reinicia e recupera sem perder saída.

**Evidência da fase 6 (desktop: UI ligada ao motor, 6b):**

| Item | Resultado |
|---|---|
| Fila nativa | `as_job_enqueue` grava `queued` no SQLite; o desktop despacha até `prefs.concurrency` jobs em worker; `job-event` atualiza a UI |
| Pausa / retoma | `reviewBeforeRender` pausa após matching; `as_job_resume` relê âncoras do checkpoint (`cache: resume`); pause/cancel cooperativos nos estágios prepare/matching/audio/mux |
| Preview | `as_preview` remux H.264/MPEG-4/MJPEG + áudio para MP4 `faststart` (sem libx264). CSP + `asset:` + `convertFileSrc` para o player WebView2 |
| Diagnóstico | Âncoras/segmentos do checkpoint; editar/adicionar/excluir/desfazer; recalcular via `as_compute_segments`; aprovar chama resume |
| i18n e teclado | pt/en nas sete telas (Configurações troca o idioma). Fila Alt+↑/↓ nos rascunhos. Diagnóstico: Espaço play/pause, setas buscam 2 s |
| Testes | `audioswitch_jobs_tests` (incluindo `request_command`). `jobs_parity.py` pairing/skip/engine/job/recover/**pause** (enqueue → pause after matching → preview MP4 → resume publica) |
| Build | CLI e `audioswitch.exe` release. CLI: 4 imports de sistema. Desktop: só DLLs do Windows (check-static-link) |
| UI no Vite | Português e English conferidos com mouse nas telas Fila, Diagnóstico, Histórico e Configurações; atalhos do diagnóstico disparam sem erro |

O gate da fase 6 está fechado: dois idiomas e os fluxos (enfileirar, pausar na revisão, preview MP4, retomar, cancelar) existem no motor e na UI. O player com proxy não foi exercido dentro do WebView2 nesta sessão — o Vite não chama o ABI; o remux MP4 foi validado pelo CLI nas fixtures `ref_plain`.

**Evidência da fase 7 (release: portátil, NSIS, licença, CI) — implementação, gate de Windows limpo ainda aberto:**

| Item | Resultado |
|---|---|
| Licença do produto | `LICENSE` (GPL-2), `COPYING` (GPL-2.0-or-later), `legal/NOTICE.md`, `legal/SOURCE.txt` |
| Tela Licenças | Inventário JSON (`apps/desktop/src/inventory.json`) com revisão, licença e se o componente entra no binário |
| Empacotamento | `scripts/package-release.ps1` gera zip portátil, zip da CLI, cópia do NSIS e `SHA256SUMS.txt`; `scripts/check-release-layout.ps1` confere avisos e hashes |
| NSIS | `tauri.conf.json`: `offlineInstaller` do WebView2, seletor pt-BR/en, `licenseFile` e recursos legais via `scripts/sync-bundle-legal.ps1` |
| Fonte correspondente | `docs/BUILD.md` descreve toolchain, FFmpeg/OpenCV estáticos, CLI, desktop e pacote |
| CI | `.github/workflows/windows.yml`: cache dos prefixos nativos, testes NMake, CLI, desktop, empacote e upload de zips/`SHA256SUMS.txt` |
| Windows limpo / rede desligada | **Não verificado.** Checklist em `docs/RELEASE.md` |

O gate da fase 7 **não fecha** até a matriz de `docs/RELEASE.md` ser executada numa VM Windows x64 sem ferramentas de build e a evidência ser arquivada.
