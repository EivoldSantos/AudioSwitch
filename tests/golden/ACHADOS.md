# Achados da caracterização do AVSync Python

Comportamento do oráculo (versão e hash em `oracle.lock.json`) observado nos goldens desta pasta. Nada aqui é decisão de projeto: cada item é o que o legado **faz**. A fase que reimplementa o trecho decide se replica ou corrige, e a diferença deliberada precisa ter teste próprio (spec 14).

Cada achado cita o golden que o prova. Os JSON ficam em `cases/` e `batch/`.

## Ambiente

| # | Achado | Evidência |
|---|---|---|
| A1 | O oráculo exige `aresample=resampler=soxr`. **Fase 3:** o FFmpeg nativo não inclui `libsoxr`; a extração PCM usa `libswresample`. Os limites WAV do golden (soxr) continuam válidos quando o nativo analisa o WAV extraído pelo oráculo (12 medições idênticas). A duração do áudio sincronizado nativo coincide com a duração medida pelo oráculo (37 casos, 5 ms). | `oracle.lock.json`, `audio_bounds.json`, `tracks_parity.py` |
| A2 | As ferramentas são localizadas por `shutil.which` no `PATH`. "Sem MKVToolNix" significa não tê-lo no `PATH`, e o harness usa um `PATH` mínimo para isso. | `common.py::tool_env`, `cases/sync_offset_nomkv*.json` |
| A3 | Sem `ffmpeg` no `PATH` o legado sai com código 1 e lista `ffmpeg` e `ffprobe` ausentes. | `cases/err_no_ffmpeg.json` |

## Decisão temporal (fase 2)

| # | Achado | Evidência |
|---|---|---|
| T1 | Em fixtures de 8 cenas de 6 s, a detecção visual produz 23 candidatos, com quase-duplicatas separadas por 0,04 s (por exemplo 24,00 / 24,04 e 30,00 / 30,04 / 30,16). Depois do filtro sobram 7 âncoras finais e 6 segmentos. A deduplicação precisa reproduzir esse filtro. | `cases/sync_offset.json` (`cache_anchors`, `visual_anchor_count`, `final_anchors`) |
| T2 | O offset fixo é resolvido com segmentos de fator 1,00000, sem alongamento. | `cases/sync_offset.json`, `cases/uniform_10s.json` |
| T3 | Com deriva de 1% o legado calcula fator por segmento entre 1,00667 e 1,01378 e mantém 6 segmentos. | `cases/sync_drift.json` (`segments_csv`) |
| T4 | **O corte de 6 s não é localizado na fixture `foreign_cut`.** Só 2 âncoras visuais sobrevivem e o último segmento (ref 12,0 s a 47,0 s) vira um único bloco com fator 0,82857 (17,14% de diferença de duração), em vez de um segmento antes e outro depois do corte. A fixture serve como baseline (a fase 2 precisa dar o mesmo resultado), mas não prova detecção de corte. Se a fase 2 quiser provar isso, é preciso uma fixture com cenas mais curtas ou mais variadas. | `cases/sync_cut.json` (`segments_csv`, `visual_anchor_count: 2`) |
| T5 | O modo uniforme com corte devolve um segmento único com fator 0,86957 (13,04% de diferença). | `cases/uniform_cut.json` |
| T6 | O primeiro segmento começa no tempo 1,000 s da referência e o último termina em 46,999 s, para uma referência de 48 s. | todos os `segments_csv` de sucesso |
| T7 | Legendas antes do primeiro limite de segmento são descartadas (`DROPPED ... before first segment boundary`), com contagem total no log. | `cases/sync_offset.json` (`warnings`) |
| T8 | `--force_sync_points` com ponto novo (15 s) soma à detecção automática: o CSV passa a ter os segmentos extras. | `cases/force_points_merged.json` |
| T9 | **Bug do legado:** ponto forçado que coincide com uma âncora detectada gera segmento de 0 s ("Invalid duration (Ref=0.000s...)") e aborta com código 1 e saída não publicada. | `cases/force_points_duplicate_anchor.json` |
| T10 | `--force_sync_only` usa só os pontos forçados e não detecta nada (`visual_anchor_count` vazio, 3 segmentos). | `cases/force_only.json` |
| T11 | Com `--db_threshold` acima do nível do sinal o legado falha com "Need at least 2 final anchors" e código 1. | `cases/err_db_threshold_above_signal.json` |

### Detalhes que a porta nativa precisa preservar (fase 2)

| # | Achado | Evidência |
|---|---|---|
| T12 | O início de áudio da referência é 1,0000417 s, não 1,0 s (índice de amostra dividido pela taxa). Com 1,0 s exato o filtro de 5 s manteria a âncora de 6 s; o legado a descarta por 4,9999583 s. A segmentação depende dos limites na casa de microssegundos. | `audio_bounds.json`, `cases/sync_offset.json` |
| T13 | O filtro de diferença máxima mede cada segmento entre vizinhos da lista já filtrada por duração, não a partir da última âncora aceita. Ao descartar uma âncora, o segmento seguinte continua sendo medido a partir dela. | `temporal.cpp` (`compute_segments`), `cases/sync_cut.json` |
| T14 | Um ponto forçado é reconhecido por igualdade exata do tempo de referência. Uma âncora detectada com o mesmo tempo também passa a ser tratada como forçada e foge dos filtros, o que explica o segmento de 0 s de T9. | `cases/force_points_duplicate_anchor.json` |
| T15 | A gramática de pontos forçados aceita o que o `int()` do Python aceita: espaços, sinal `+`, `_` entre dígitos (`1_0`). Dígitos Unicode não ASCII não são reproduzidos. | `temporal_parity.py` (331 entradas comparadas com o oráculo) |
| T16 | **O resultado do legado depende da CPU.** O `swscale` do FFmpeg com SIMD converte yuv→RGB com arredondamento diferente do caminho em C (58% dos pixels do cinza diferem em ±1 nas fixtures), e isso muda quadros escolhidos no filtro de similaridade. Com `-cpuflags 0` o oráculo e o nativo coincidem pixel a pixel. As âncoras gravadas nos goldens (com SIMD) diferem em detalhe (ex.: `sync_offset` 23 contra 22 âncoras), mas os 34 CSVs de segmentos coincidem. | `visual_parity.py` |
| T17 | Para vídeo de 10 bits o FFmpeg negocia `rgb48be` para o PNG. O `cv2.imread(IMREAD_GRAYSCALE)` converte para cinza em 16 bits com pesos 9797/19234/3737 e arredondamento `+16384`, e só então descarta o byte baixo. Em 8 bits os mesmos pesos valem sem arredondamento. | `visual_parity.py` (vídeo de 10 bits gerado com libx265) |
| T18 | O FFmpeg do oráculo comprime PNG com **zlib-ng** (reporta `1.3.2.zlib-ng`). O tamanho do PNG, que desempata quadros parecidos, não é reproduzível byte a byte com zlib 1.3.1 nem com zlib-ng 2.3.3 (desvio de até ~8%). | `visual_parity.py` (desvio máximo por vídeo) |
| T19 | Os limites de áudio do estágio uniforme vêm de uma extração rápida a **8 kHz mono** (soxr), não dos WAV a 48 kHz do sync. Na referência, o início passa de 1,0000417 s (48 kHz) para 1,000125 s (8 kHz). A interpolação das amostras usa esses valores; a segmentação posterior continua nos 48 kHz. | `audio_bounds.json` (`quick`), `cases/uniform_*.json` |
| T20 | `--uniform_ref_aspect_ratio` e `--uniform_foreign_aspect_ratio` são parseados, mas `_build_aspect_pad_filter` ignora o par (w, h) e sempre gera `scale=854:480:force_original_aspect_ratio=decrease,pad=854:480:...`. O caso `uniform_aspect` só muda recorte (0,6), limiar (0,6) e o gate de qualidade. | `AVSync.py` (`_build_aspect_pad_filter`), `cases/uniform_aspect.json` |

## Faixas e saída (fases 3 e 4)

| # | Achado | Evidência |
|---|---|---|
| S1 | Com MKVToolNix o resultado preserva capítulos (4), anexo de fonte (1) e faixas originais, e acrescenta a faixa de áudio e as legendas SRT e ASS com idioma `por`. | `cases/sync_offset.json` (`output_inventory`) |
| S2 | **Sem MKVToolNix e com anexo na referência o fallback do FFmpeg falha** ("Invalid argument" no muxer Matroska, código 1). Sem anexo (`ref_plain.mkv`) o fallback funciona e preserva os 4 capítulos, mas a saída não tem anexo. **Fase 4:** o nativo copia filename/mimetype/extradata e publica o anexo (mesmo SHA-256 do golden `sync_offset`). | `cases/sync_offset_nomkv.json` (falha), `cases/sync_offset_nomkv_plain.json` (sucesso), `mux_parity.py` |
| S3 | **Saída `.mp4` falha** quando há legendas SRT/ASS (`-c:s copy` não cabe no MP4; "Nothing was written into output file"). Com `--no_subtitles` funciona, e o anexo vira um stream `bin_data`. O resultado é igual com e sem anexo na referência. | `cases/mux_mp4_output.json`, `cases/mux_mp4_output_plain.json`, `cases/mux_mp4_no_subtitles.json` |
| S4 | Na falha de mux o legado sai com código 1, remove o `.wav` temporário e termina o log em "Muxing failed / Process aborted". O inventário da saída não é gravado para casos com falha. | `cases/mux_mp4_output.json` (`failure_tail`) |
| S5 | O codec do áudio injetado segue `--mux_foreign_codec`: `ac3` resulta em `ac3`; `copy` resulta em `pcm_s16le`, porque o temporário é WAV e "copy" só o repassa. | `cases/mux_ac3.json`, `cases/mux_codec_copy.json` (`output_inventory`) |
| S6 | `--foreign_tracks all` traz as faixas `por` e `spa`. `--foreign_tracks 2,9` (o índice 9 não existe) entrega só `spa`, sem erro. `--foreign_tracks 7,8` (nenhum válido) sai com 1. | `cases/tracks_all.json`, `cases/tracks_indices.json`, `cases/err_foreign_tracks_none_valid.json` |
| S7 | Com `--foreign_lang x1` (código inválido) o legado sai com 1 e a mensagem cita `invalid language 'None'`, não `'x1'`. Vale conferir contra a spec 08. | `cases/err_invalid_lang.json` |
| S8 | O atraso de áudio (`ref_delay`) **não** entra na fórmula das legendas. A primeira cue do `foreign_offset` (3,00–6,00 s) cai antes do primeiro segmento (3,00 s) e é descartada; as demais são esticadas só com o mapa de segmentos. ASS preserva cabeçalho, estilos e vírgulas no texto. | `cases/sync_offset.json` (`warnings` DROPPED), `tracks_parity.py` (71 streams) |
| S9 | PGS/VobSub (`hdmv_pgs_subtitle`, `dvd_subtitle`, `xsub`) são passthrough: o legado extrai sem retiming. As fixtures sintéticas não têm bitmap; o nativo classifica o codec e copia o payload. | `AVSync.py` (`BITMAP_CODECS`), spec 06 |

## Cache, CLI e processo

| # | Achado | Evidência |
|---|---|---|
| C1 | **Bug do legado:** com cache válido a segunda execução pede QC e não gera nenhuma imagem (`Skipping QC image generation: Frame extraction directories not found`). A primeira execução gera 5 imagens. | `cases/cache_miss_hit_qc.json` (`qc_dirs.qc1` com 5 arquivos, `qc2` vazio) |
| C2 | O cache é um pickle `CACHE_VERSION 18` em `.avsync_cache`, ao lado da saída. Contém `visual_anchors_details` com nomes de frames e tempos. | `cases/*.json` (`cache_anchors.version: 18`) |
| C3 | Saída existente é sobrescrita com aviso (`Output file ... will be overwritten`) e a execução termina com 0. | `cases/cache_miss_hit_qc.json` (segunda execução), `cases/existing_output.json` |
| C4 | Erros de argparse saem com código 2; erros de execução com código 1. | `cases/err_*.json` |
| C5 | Sem terminal e sem `--auto_detect` o legado **não trava**: segue com a seleção automática e sai com 0. | `cases/err_no_tty_no_autodetect.json` |
| C6 | `--qc_dir` não criável gera erro de validação com a mensagem do SO. A mensagem é localizada (pt-BR), então o harness a reduz a `[WinError N] <OS_MSG>`. | `cases/err_unwritable_qc.json` |

## Batch (`AVSync_batch.py`)

Os 17 cenários estão em `batch/`. Resumo do que fica registrado:

- Pareamento por `SxxExx` (formatos variados em `code_formats`); arquivos sem código e não pareados são listados e ignorados.
- Código repetido na referência ou na estrangeira aborta com código 1 antes de processar (`duplicate_ref`, `duplicate_foreign`).
- Saída existente é pulada, a menos que `--overwrite` seja passado (`skip_existing`, `overwrite_existing`).
- O nome da saída é o nome do arquivo de referência.
- Falha em um episódio não interrompe os demais, mas o código final é 1 (`failure_continues`).
- Pasta ausente e `--engine` inexistente saem com 1; pasta vazia sai com 0.
- `--auto_detect` é injetado e os argumentos extras são repassados ao motor (`passthrough_args`).

## Limitações do baseline

- Fixtures sintéticas (lavfi, 8 cenas de 6 s). Não cobrem conteúdo real, animação, planos escuros ou estáticos, PGS/VobSub nem faixas com silêncio longo. Essas lacunas da matriz da spec 14 seguem abertas.
- T4 mostra que a fixture `foreign_cut` não discrimina o que o nome sugere. Reavalie antes de usá-la como prova na fase 2.
- Executado em um único ambiente (Windows 11 pt-BR, `oracle.lock.json`). Outro locale ou outra versão do FFmpeg pode mudar mensagens e, em tese, scores; a normalização cobre as variações conhecidas.
