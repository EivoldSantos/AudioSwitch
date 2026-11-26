# Caracterização do AVSync Python (fase 1)

Este harness usa o `AVSync.py` como **oráculo**: roda o legado sobre fixtures conhecidas, normaliza o que varia entre execuções e grava snapshots em `tests/golden/`. O motor C++ será comparado contra esses snapshots nas fases seguintes. Nada aqui entra no produto final.

## Pré-requisitos (apenas na máquina de caracterização)

| Item | Versão fixada | Onde fica registrado |
|---|---|---|
| `AVSync.py` / `AVSync_batch.py` | commit `4ff4369`, SHA-256 no lock | `tests/golden/oracle.lock.json` |
| Python e pacotes | 3.14.7, opencv-python 5.1.0.95, numpy 2.5.5, scipy 1.18.1, Pillow 13.0.0, ImageHash 4.3.2, tqdm 4.70.1 | idem |
| FFmpeg **full** (precisa de `libsoxr`) | 9.1, build gyan.dev | idem, com URL e SHA-256 do pacote |
| MKVToolNix | 75.0.0 | idem |

O build "essentials" do FFmpeg **não serve**: o `AVSync.py` chama `aresample=resampler=soxr` e falha na extração de áudio.

Instale as dependências Python numa venv e defina:

```powershell
$env:AVSYNC_PY       = 'C:\caminho\avsync\AVSync.py'
$env:FFMPEG_BIN_DIR  = 'C:\caminho\ffmpeg-9.1-full_build\bin'
$env:MKVTOOLNIX_DIR  = 'C:\caminho\mkvtoolnix'   # opcional; sem ela só os casos sem MKVToolNix rodam
```

Os scripts rodam com o mesmo Python que executa o `AVSync.py`. O harness monta um `PATH` mínimo por caso, então a presença de ferramentas no `PATH` do usuário não interfere.

## Comandos

Execute a partir de `tests/characterization/`:

| Comando | Efeito |
|---|---|
| `python make_fixtures.py [--check]` | Gera as fixtures em `tests/fixtures/generated/` (ignoradas pelo Git) e confere com `tests/fixtures/fixtures.lock.json` |
| `python capture_oracle.py [--check]` | Grava ou confere `oracle.lock.json` |
| `python inventory_flags.py [--check]` | Extrai as flags dos parsers reais para `flags.json` e `flags.md` e compara com a spec 08 |
| `python run_baseline.py --list` | Lista os casos |
| `python run_baseline.py --record [--cases a,b]` | Reexecuta o oráculo e regrava `tests/golden/cases/*.json` |
| `python run_baseline.py --check [--cases a,b]` | Reexecuta e falha se algum campo divergir do golden |
| `python batch_baseline.py --record\|--check` | Mesmo para o pareamento `SxxExx` do `AVSync_batch.py` |
| `python capture_audio_bounds.py [--check]` | Grava ou confere `audio_bounds.json`: início e fim exatos do conteúdo de áudio a 48 kHz (sync) e a 8 kHz mono (`quick`, estágio uniforme), a −40 e −30 dB |
| `python temporal_parity.py [--cases a,b] [--no-grammar]` | Fase 2: compara a lógica temporal nativa com o baseline (CSV de segmentos, contagens, gramática de pontos forçados, edição manual). Exige `AUDIOSWITCH_CLI` |
| `python visual_parity.py [--frames-only\|--anchors-only\|--uniform-only\|--grabs-only] [--cases a,b]` | Fase 2: matching visual nativo contra o oráculo (`-cpuflags 0`): cenas, âncoras, grabs 854×480 e amostragem uniforme (os 3 casos `uniform_*`, CSV contra o baseline). Exige `AUDIOSWITCH_CLI` e `libx265` no FFmpeg para o vídeo de 10 bits |
| `python tracks_parity.py [--subs-only\|--tracks-only\|--bounds-only\|--audio-only] [--cases a,b]` | Fase 3: remap SRT/ASS (arquivo idêntico ao oráculo), seleção `--foreign_tracks`, limites WAV (samples iguais a `audio_bounds.json`) e sync iterativo (duração a 5 ms da medida do oráculo). Exige `AUDIOSWITCH_CLI` |
| `python mux_parity.py [--cases matroska,codecs,mp4,retry,collision,extract]` | Fase 4: mux in-process (libavformat), preservação de capítulos/anexo, codecs aac/ac3/copy, MP4+SRT rejeitado, falha recuperável, commit atômico e extração pós-mux. Exige `AUDIOSWITCH_CLI` |
| `python jobs_parity.py [--cases pairing,skip,engine,job,recover]` | Fase 5: pareamento `SxxExx` contra os goldens de lote, skip de saída existente, `--engine` só avisa migração, um job real com mux e cache JSON, recuperação SQLite (interrupted/completed). Exige `AUDIOSWITCH_CLI` |

`temporal_parity.py` usa as âncoras do checkpoint (`cache_anchors`) e os limites de `audio_bounds.json` (48 kHz) como entrada da segmentação nativa com a política `legacy`. Os limites precisam ser exatos: o início real da referência é 1,0000417 s, e com 1,0 s o filtro de 5 s manteria uma âncora que o legado descarta. Os casos `uniform_*` são cobertos por `visual_parity.py`: as âncoras extras não ficam no checkpoint e dependem do estágio visual mais a extração a 8 kHz.

## Fixtures

Geradas por script com FFmpeg, de forma determinística (as quatro fontes `lavfi` que dependiam de aleatoriedade foram trocadas; `make_fixtures.py --check` reproduz os hashes). O conteúdo tem 8 cenas de 6 s e a verdade de terreno é conhecida:

| Arquivo | Relação com a referência |
|---|---|
| `ref.mkv` | Vídeo de 48 s, áudio `eng`, 4 capítulos, 1 anexo, títulos de faixa |
| `ref_plain.mkv` | Igual, sem anexo (isola o caminho de fallback do FFmpeg) |
| `foreign_offset.mkv` | Intro de 2,0 s; duas faixas de áudio (`por`, `spa`); legendas SRT e ASS |
| `foreign_drift.mkv` | Intro de 1,5 s e conteúdo 1% mais lento |
| `foreign_cut.mkv` | Intro de 1,0 s e remoção de [18 s, 24 s) |

## O que o snapshot registra

Código de saída; âncoras com score, quantidade de âncoras visuais, âncoras finais e segmentos, atraso calculado, duração do áudio final, seleção de streams, eventos de cache, rota de mux, avisos e erros normalizados (do log em modo DEBUG); linhas do CSV de segmentos; âncoras do cache; inventário da saída (streams, idiomas, títulos, flags, capítulos, hash dos anexos); lista de arquivos gerados com hash dos textuais e WAV; arquivos de QC. Caminhos, timestamps, tempos e nomes temporários são normalizados. Floats comparam com tolerância de 1e-3; nenhuma outra tolerância existe.

## Como ler uma divergência

Uma diferença em `--check` quer dizer que o oráculo mudou (versão de FFmpeg, OpenCV, Python) ou que o harness mudou. Confira `capture_oracle.py --check` antes de aceitar um golden novo, e registre o motivo na revisão.
