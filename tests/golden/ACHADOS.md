# Achados da caracterização do AVSync Python

Comportamento do oráculo (versão e hash em `oracle.lock.json`) observado nos goldens desta pasta. Nada aqui é decisão de projeto: cada item é o que o legado **faz**. A fase que reimplementa o trecho decide se replica ou corrige, e a diferença deliberada precisa ter teste próprio (spec 14).

Cada achado cita o golden que o prova. Os JSON ficam em `cases/` e `batch/`.

## Ambiente

| # | Achado | Evidência |
|---|---|---|
| A1 | O oráculo exige `aresample=resampler=soxr`. O FFmpeg "essentials" não tem `libsoxr`; só o build "full" roda. A configuração real do FFmpeg do produto precisa incluir `libsoxr` (ou o filtro precisa ser trocado e re-caracterizado). | `oracle.lock.json` (`ffmpeg.libsoxr_enabled: true`, `ffmpeg.why_full`) |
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

## Faixas e saída (fases 3 e 4)

| # | Achado | Evidência |
|---|---|---|
| S1 | Com MKVToolNix o resultado preserva capítulos (4), anexo de fonte (1) e faixas originais, e acrescenta a faixa de áudio e as legendas SRT e ASS com idioma `por`. | `cases/sync_offset.json` (`output_inventory`) |
| S2 | **Sem MKVToolNix e com anexo na referência o fallback do FFmpeg falha** ("Invalid argument" no muxer Matroska, código 1). Sem anexo (`ref_plain.mkv`) o fallback funciona e preserva os 4 capítulos, mas a saída não tem anexo. | `cases/sync_offset_nomkv.json` (falha), `cases/sync_offset_nomkv_plain.json` (sucesso) |
| S3 | **Saída `.mp4` falha** quando há legendas SRT/ASS (`-c:s copy` não cabe no MP4; "Nothing was written into output file"). Com `--no_subtitles` funciona, e o anexo vira um stream `bin_data`. O resultado é igual com e sem anexo na referência. | `cases/mux_mp4_output.json`, `cases/mux_mp4_output_plain.json`, `cases/mux_mp4_no_subtitles.json` |
| S4 | Na falha de mux o legado sai com código 1, remove o `.wav` temporário e termina o log em "Muxing failed / Process aborted". O inventário da saída não é gravado para casos com falha. | `cases/mux_mp4_output.json` (`failure_tail`) |
| S5 | O codec do áudio injetado segue `--mux_foreign_codec`: `ac3` resulta em `ac3`; `copy` resulta em `pcm_s16le`, porque o temporário é WAV e "copy" só o repassa. | `cases/mux_ac3.json`, `cases/mux_codec_copy.json` (`output_inventory`) |
| S6 | `--foreign_tracks all` traz as faixas `por` e `spa`. `--foreign_tracks 2,9` (o índice 9 não existe) entrega só `spa`, sem erro. `--foreign_tracks 7,8` (nenhum válido) sai com 1. | `cases/tracks_all.json`, `cases/tracks_indices.json`, `cases/err_foreign_tracks_none_valid.json` |
| S7 | Com `--foreign_lang x1` (código inválido) o legado sai com 1 e a mensagem cita `invalid language 'None'`, não `'x1'`. Vale conferir contra a spec 08. | `cases/err_invalid_lang.json` |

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
