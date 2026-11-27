# Linha de base, metas e metodologia de medição

## O que existe hoje

**Desempenho: nada medido.** Não há tempo por etapa, CPU, RAM, I/O, latência de UI nem latência de cancelamento publicados para nenhum commit. Qualquer percentual de ganho citado antes desta revisão não tinha base. Tamanho de instalador e tempo de compilação não são métricas de processamento.

**Paridade funcional: medida em fixtures** (`15-sequencia-de-implementacao.md:61,73,90,93`): 37 casos de duração de áudio a até 5 ms do oráculo, 12 limites WAV com amostras idênticas, 71 streams de legenda, 34 CSVs de segmentos e 36 casos de âncoras. São o critério de não regressão de qualquer otimização, não medidas de desempenho.

**Removido da versão anterior:** a linha "progresso: scheduler 400 ms" como linha de base. 400 ms é o período de `spawn_worker` (`main.rs:82-87`), que decide quando iniciar jobs; ele não mede progresso. O progresso exibido é um mapa fixo por etapa (`types.ts:281-296`, UX-05).

## Estimativas analíticas do caso de referência

Calculadas a partir do código, sem execução. Servem para priorizar e para saber o que procurar na primeira medição; nenhuma deve ser citada como resultado.

**Caso de referência:** episódio de 45 min, referência e estrangeiro em MKV de 2,5 GB cada, uma faixa estrangeira, legendas de texto no estrangeiro, configuração padrão (`useCache=true`, `muxCodec=aac`, `similarityThreshold=4`). PCM s16 estéreo 48 kHz = 192.000 B/s ≈ 518 MB por faixa de 45 min.

| Quantidade | Estimativa | Origem no código | Item |
|---|---|---|---|
| Temporários deixados por job | ≈ 1,56 GB (`ref.wav` + `foreign-1.wav` + `synced-1.wav`) | `job.cpp:309,324,423-425`, nenhuma remoção | MTR-01 |
| O mesmo para 100 episódios | ≈ 156 GB | idem | MTR-01 |
| Pico transitório de RAM na chave de cache | ≈ 2 × 2,5 GB = 5 GB, repetido em `load` e `save` | `cache.cpp:128-135,161-163,178-180` | MTR-02 |
| Pico de RAM no fim do sync | ≈ 2,6 GB (45 min); ≈ 6,9 GB (2 h) | `job.cpp:312`, `audio.cpp:545`, `wav.cpp:61-77` | MTR-06 |
| Bytes lidos por job | ≈ 25 GB contra ≈ 7,5 GB de mínimo teórico | ver tabela abaixo | MTR-08 |
| Quadros de cena retidos | 230.400 B por quadro; ≈ 460 MB para 1.000 cenas por vídeo | `visual.cpp:15-16`, `scene.cpp:318` | MTR-09 |

**Detalhe dos bytes lidos (MTR-08):**

| Passe | Referência | Estrangeiro |
|---|---|---|
| Hash da chave em `load_anchors` | 2,5 GB | 2,5 GB |
| Hash da chave em `save_anchors` | 2,5 GB | 2,5 GB |
| Extração de áudio | 2,5 GB | 2,5 GB |
| Extração de cenas | 2,5 GB | 2,5 GB |
| Extração de legendas | — | 2,5 GB |
| Remux final | 2,5 GB | — |
| **Total** | **12,5 GB** | **12,5 GB** |

Os WAVs somam outros ≈ 2,6 GB entre escritas e releituras. O mínimo teórico considera um passe de análise por entrada (áudio, cenas e legendas juntos) e um remux da referência: 3 × 2,5 GB.

## Pontos de medição por achado

| Item | O que medir | Como |
|---|---|---|
| MTR-01 | Bytes em `.audioswitch-work` depois de cada estado terminal e depois de matar o processo | Listagem recursiva antes e depois |
| MTR-02 | Private bytes e tempo da chave; bytes lidos com cache ligado e desligado | Contadores de processo durante `load_anchors`/`save_anchors` |
| MTR-05 | Intervalo entre o pedido de cancelamento e o retorno do worker, por etapa | Timestamps monotônicos no log do job |
| MTR-06 | Pico de private bytes por etapa de áudio, arquivos de 45 min e 2 h | Amostragem de 100 ms do processo |
| MTR-08 | Bytes lidos e escritos por etapa | `GetProcessIoCounters` antes e depois de cada etapa |
| MTR-09 | Tempo por subetapa do matching (decode, cinza, pHash, PNG, `matchTemplate`) | Temporizadores em `scene.cpp` e `visual.cpp` |
| MTR-10 | Tempo até o primeiro quadro do preview com e sem mux concorrente | Evento `canplay` no WebView2 |
| ST-06 / UX-13 | Latência de input até o frame pintado; tarefas longas; renders por segundo | Event Timing API, traço de desempenho do WebView2, React Profiler |
| ST-10 | Memória e handles ao longo de 100 jobs | Série de private bytes e contagem de handles a cada job |
| UX-05 | Maior intervalo sem mudança de progresso visível | Registro dos eventos de progresso recebidos pela UI |

## Metas

| Indicador | Linha de base | Meta | Itens |
|---|---|---|---|
| Temporários após estado terminal | ≈ 1,56 GB por job (estimativa) | 0 bytes em `.audioswitch-work` | MTR-01 |
| RAM da chave de cache | ≈ 2× a entrada (estimativa) | ≤ 64 MiB, independente do tamanho | MTR-02 |
| Pico de RAM do áudio (2 h) | ≈ 6,9 GB (estimativa) | ≤ 1,25 × um PCM completo (≈ 1,73 GB) | MTR-06 |
| Bytes lidos por job | ≈ 25 GB (estimativa) | redução ≥ 40% | MTR-02, MTR-08 |
| Cancelamento | não medido | p95 < 2 s em todas as etapas | MTR-05 |
| Resposta da UI com 2 jobs ativos | não medido | p95 < 100 ms do input ao frame | ST-06, UX-13 |
| Intervalo sem progresso visível | não medido; mapa fixo por etapa | ≤ 5 s em etapas longas | UX-05 |
| Lote | sem execução registrada | 100/100 com falhas isoladas, retomada após reinício | ST-10 |
| Crescimento de memória e handles | não medido | ≤ 5% entre os jobs 20 e 100 | ST-10 |
| Tempo total | não medido | não piorar mais de 5% em nenhum caso; ganho só quando medido | todos |
| Integridade | fixtures existentes | 100% dos goldens idênticos | todos |

Metas não autorizam sacrificar integridade, qualidade de áudio e vídeo ou estabilidade. Se CPU ou disco já estiverem saturados, o relatório mostra a saturação e o objetivo passa a ser não regredir.

## Corpus

Versionar um manifesto com SHA-256, tamanho, origem e licença, contêiner, codecs, duração, resolução, FPS, taxa e canais de áudio, número de streams e configuração do job. Matriz mínima:

1. MKV e MP4; 480p, 1080p e 4K; curtos (< 5 min), episódio (45 min) e filme (2 h); CFR e VFR.
2. Vídeo H.264 e HEVC 8/10 bits; áudio AAC, AC3, FLAC e PCM.
3. Uma e várias faixas de áudio; legendas SRT, ASS, PGS e VobSub; capítulos e anexos de fonte.
4. Mono e multicanal; deslocamento, deriva, silêncio, cortes, cenas repetidas; arquivo truncado para os testes de erro (MTR-04).
5. Caminhos com acento, espaço, UNC e mais de 260 caracteres (MTR-07).
6. 100 pares variados para lote (ST-10).

Não publicar mídia sem licença.

## Ambiente

Registrar commit e diff local, flags de build, versões de FFmpeg, OpenCV e core, CPU e núcleos lógicos, RAM, versão do Windows, plano de energia, modelo de disco e sistema de arquivos, espaço livre, pasta de origem e destino, concorrência, JSON de configuração, hashes das fixtures, versão do WebView2 e estado do cache (frio ou quente). Linha de base e candidato rodam na mesma máquina, com o mesmo build mode.

## Protocolo

1. Compilar linha de base e candidato com as mesmas flags; não mudar fixtures nem configuração entre eles.
2. Pelo menos cinco rodadas válidas por caso; guardar todas; excluir só com causa documentada; aumentar rodadas se a variação for alta.
3. Separar cache frio e quente.
4. Rodar job único e sequência; varrer concorrência 1, 2, 4 e 8 enquanto a memória permitir, registrando onde parou e por quê.
5. Medir por etapa e de ponta a ponta: probe, extração de áudio, cenas, matching, uniforme, sync, legendas, encode, mux, publish, preview, persistência e UI.
6. Coletar tempo de parede e de CPU, working set, private bytes, threads, handles e bytes de I/O (contadores do processo ou ETW/WPR).
7. Medir latência de UI (p50, p95, p99), latência de cancelamento por etapa e tempo até o primeiro quadro do preview.
8. Rodar o lote de 100 com falhas injetadas e reinício no meio.
9. Ao fim de cada caso, validar status, duração, streams, tags, capítulos, anexos, timestamps, hash dos payloads copiados, checagens de áudio e legenda e ausência de temporários.

## Formato do relatório

Um JSON por rodada:

```json
{
  "caseId": "ep45-mkv-1080p-1track",
  "commit": "1387520",
  "dirty": false,
  "env": { "cpu": "", "logicalCores": 0, "ramGiB": 0, "os": "", "disk": "", "webview2": "" },
  "config": {},
  "inputs": [{ "path": "", "sha256": "", "bytes": 0 }],
  "cacheMode": "cold",
  "repetition": 1,
  "concurrency": 1,
  "stages": [
    { "name": "extract_audio", "wallMs": 0, "cpuMs": 0, "peakPrivateBytes": 0, "readBytes": 0, "writeBytes": 0 }
  ],
  "totalWallMs": 0,
  "cancelLatencyMs": null,
  "ui": { "inputP95Ms": null, "longTasks": null },
  "outputs": [{ "path": "", "sha256": "", "streams": [] }],
  "tempBytesRemaining": 0,
  "goldens": { "passed": 0, "failed": 0 }
}
```

Estatística: todas as amostras, mediana, MAD, mínimo e máximo; p95 quando houver amostras suficientes; comparação pela razão de medianas, caso a caso.

## Regra de aceitação

Um ganho só vale se linha de base e candidato tiverem a mesma entrada, a mesma configuração, saída semanticamente igual e medições comparáveis. Não aprovar ganho de tempo ou memória com corrupção, regressão de qualidade, cancelamento mais lento ou saída substituída indevidamente. Relatar os casos que pioraram, sem escondê-los atrás de uma média. Toda meta declarada como atingida aponta para os JSONs e os hashes que a comprovam.
