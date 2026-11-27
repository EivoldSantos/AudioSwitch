# Auditoria do motor de processamento

## Escopo

Leitura de `core/src` (job, áudio, WAV, cache, cena, matching, amostragem uniforme, mux, commit, preview, store) e da ponte `core-bridge/src/lib.rs`. Nada foi compilado nem executado nesta revisão. Custos e picos citados como "estimativa" são calculados a partir do código e dos formatos, não medidos; o método de medição está em [benchmarks.md](benchmarks.md).

## Percurso de um job

`job.cpp::run_job_with` (`job.cpp:258-500`) executa, em ordem: abrir o store; testar o destino; probe de referência e estrangeiro; selecionar faixas; extrair a referência para `ref.wav` e cada faixa estrangeira para `foreign-N.wav` (decode completo + WAV em disco); medir limites de áudio relendo cada WAV; matching (cache ou extração de cenas dos dois vídeos + `find_anchors` + amostragem uniforme opcional); segmentação; `sync_audio` por faixa (lê WAV, aplica `atempo` por segmento, grava `synced-N.wav`); extrair e remapear legendas do estrangeiro; mux (recodifica WAV para AAC/AC3 se pedido, remux para staging, publica); extração pós-mux opcional; CSV. Pausa e cancelamento são consultados em `halt_if_requested` entre etapas.

Esse percurso explica a ordem de prioridade abaixo: os itens P0 acontecem em todo job com configuração padrão.

---

## MTR-01 — Diretório de trabalho nunca é removido (E17, P0)

**Evidência.** `work_path` (`job.cpp:54-59`) cria `<pasta da saída>\.audioswitch-work\<id>` e `ensure_dirs(work)` (`job.cpp:307`) o cria. Nele ficam `ref.wav` (`job.cpp:309`), `foreign-N.wav` (`job.cpp:324`), `synced-N.wav` (`job.cpp:423-425`) e as legendas extraídas (`job.cpp:446`). Não existe chamada de remoção desse diretório em `core/` nem em `src-tauri` (busca por `remove_all`, `RemoveDirectory`, `audioswitch-work`). Só os `.m4a/.ac3` temporários do encode são apagados (`mux.cpp:733,823`). `delete_job` também não toca o diretório (`main.rs:267-304`).

**Justificativa.** PCM s16 estéreo 48 kHz ocupa 192.000 B/s. Para um episódio de 45 min com uma faixa estrangeira ficam ~518 MB × 3 ≈ 1,56 GB por job ao lado da saída; um lote de 100 episódios deixa ~156 GB. A versão anterior desta auditoria afirmava que os temporários eram limpos nas rotas normais; isso é falso.

**Solução.** Objeto RAII de diretório de trabalho em `run_job_with` que remove o diretório no retorno (sucesso, falha, cancelamento), com exceção explícita para pausa na revisão se a retomada passar a reutilizar os WAVs (hoje a retomada reextrai tudo, `job.cpp:529-556`). Gravar um manifesto (`.audioswitch-work/<id>/owner.json` com ID e PID) e, na abertura do store, remover apenas diretórios cujo manifesto pertença a jobs terminais. Nunca seguir links nem apagar fora de `.audioswitch-work`.

**Aceite.**
- Após job concluído, falho, cancelado ou excluído, `.audioswitch-work\<id>` não existe; teste automatizado em `jobs_tests.cpp` cobre os quatro caminhos.
- Após matar o processo no meio do áudio e reabrir o app, o diretório órfão é removido na inicialização; arquivos fora de `.audioswitch-work` permanecem com o mesmo SHA-256.
- Lote de 10 episódios termina com espaço livre igual ao inicial menos o tamanho das saídas (tolerância 1 MB).

## MTR-02 — Chave de cache lê os arquivos de mídia inteiros para a RAM (E27, P0)

**Evidência.** `file_sha256` (`cache.cpp:128-135`) faz `buffer << in.rdbuf()` seguido de `buffer.str()`, que copia o conteúdo: pico de ~2× o tamanho do arquivo. `cache_key` (`cache.cpp:137-154`) chama isso para `config.ref` e `config.foreign`. `load_anchors` calcula a chave quando `useCache` é verdadeiro (padrão, `types.ts:219`), e `save_anchors` calcula de novo sem consultar `use_cache` (`cache.cpp:161-163`; chamado sempre em `job.cpp:361`). O SHA-256 é implementado à mão, em uma thread (`cache.cpp:20-97`). `save_anchors` também cria `.avsync_cache` ao lado da saída com o cache desligado.

**Justificativa.** Com dois MKV de 2,5 GB: quatro leituras completas (10 GB lidos) e picos transitórios de ~5 GB de RAM. Em máquinas de 8 GB isso provoca paginação ou `bad_alloc`, que `guarded` transforma em "Native operation failed" sem contexto. É provavelmente o maior pico de memória do pipeline, maior que o PCM.

**Solução.** Calcular a chave uma vez por job e reutilizá-la em `load` e `save`. Trocar o conteúdo integral por uma impressão digital barata e estável: caminho canônico, tamanho, data de modificação e hash de blocos amostrados (por exemplo, primeiros, últimos e N blocos intermediários de 1 MiB), lidos em streaming. Não salvar nem criar a pasta quando `useCache=false`. Incrementar `kAlgorithm` para invalidar caches antigos.

**Aceite.**
- Pico de private bytes durante o cálculo da chave ≤ 64 MiB independentemente do tamanho da entrada (medido com arquivo de 4 GB).
- Tempo da chave < 1 s em SSD para arquivo de 4 GB, com cache quente e frio registrados.
- Com `useCache=false`, nenhuma leitura de hash e nenhuma pasta `.avsync_cache` criada.
- Mudar 1 byte em bloco amostrado ou a data de modificação invalida o cache; goldens `cache_miss_hit_qc` e `cache_disabled` continuam passando.

## MTR-03 — Sobrescrita forçada no mux e na retomada (E04, P0)

**Evidência.** `mux_request.overwrite = config.overwrite || true` (`job.cpp:470`) vale sempre `true`. `resume_job` define `config.overwrite = true` (`job.cpp:545`), o que também desativa o teste de destino existente (`job.cpp:273-280`) em toda retomada, nova tentativa e aprovação de revisão. Com `overwrite`, `publish` adiciona `MOVEFILE_REPLACE_EXISTING` (`commit.cpp:108-109`).

**Correção da versão anterior.** Não é preciso inventar um commit sem janela de corrida: `MoveFileExW` sem `MOVEFILE_REPLACE_EXISTING` já falha de forma atômica se o destino existir (`ERROR_ALREADY_EXISTS`, mapeado para `output_exists` em `commit.cpp:114-115`). O staging fica na mesma pasta do destino (`commit.cpp:15-22`), então o rename é no mesmo volume. Basta propagar a opção.

**Solução.** Remover `|| true`. Na retomada, preservar o `overwrite` original do job; se o destino passou a existir porque o próprio job o publicou, tratar como concluído em vez de republicar. Expor o conflito como estado `failed` com código `output_exists` e ação sugerida na UI.

**Aceite.**
- Teste cria o destino depois de `run_job_with` começar: com `overwrite=false`, o job termina `failed/output_exists` e o SHA-256 do arquivo criado não muda.
- Retomar um job com `overwrite=false` cujo destino foi criado por terceiro não o substitui.
- Com `overwrite=true`, a saída é substituída e nenhum `.as-tmp` fica na pasta.

## MTR-04 — Erro de leitura tratado como fim de arquivo (E03, P1)

**Evidência.** `while (av_read_frame(...) >= 0)` em `extract_audio` (`audio.cpp:431`), `extract_subtitles` (`audio.cpp:636`), `encode_wav` (`mux.cpp:393`), `remux` (`mux.cpp:538`), `extract_one` (`mux.cpp:633`), `keyframe_time` (`mux.cpp:956`), `copy_video_clip` (`mux.cpp:989`) e o laço de áudio do preview (`mux.cpp:1267`). Depois do laço há flush, `write_wav` ou `av_write_trailer` e publicação. `extract_audio` também ignora o retorno de `avcodec_send_packet` (`audio.cpp:463`). A extração de cenas e o grab já fazem certo (`scene.cpp:381-383`, `grab.cpp:192-193`).

**Justificativa.** Um disco removível desconectado ou um arquivo truncado geram WAV mais curto ou MKV fechado e publicado como válido. O `trim_or_pad` do sync esconde a diferença com silêncio.

**Solução.** Um helper `read_packet` que devolve `{ok, eof, error}`; só `AVERROR_EOF` encerra normalmente. Erros de decode contam numa estatística e, acima de um limite configurável, falham a etapa.

**Aceite.** Injetar erro de I/O (wrapper `AVIOContext` que falha após N bytes) em cada um dos oito laços: a etapa termina `failed` com a mensagem do FFmpeg, nada é publicado e a saída pré-existente mantém o SHA-256. Goldens de áudio (37 casos) e mux continuam idênticos.

## MTR-05 — Cancelamento não chega a todas as operações longas (E01, P1)

**Evidência.** O que já funciona: `extract_audio` consulta `request.cancel` a cada pacote (`audio.cpp:388-462`; ligado em `job.cpp:311,327`) e a extração de cenas para quando o callback devolve `false` (`scene.cpp:390`; `job.cpp:162`). A versão anterior dizia que o decode de áudio não abortava; isso está errado.

O que não cancela: `find_anchors` (`job.cpp:170`), `sample_uniform` chamado sem `ProgressFn` apesar de suportá-lo (`job.cpp:210`, `uniform.cpp:183`), `sync_audio` (`job.cpp:432`; `atempo` iterativo por segmento), `extract_subtitles` (`job.cpp:449`), `encode_wav` e `remux` dentro de `mux` (`job.cpp:472`), `cache_key` (MTR-02) e `preview` (`mux.cpp:1038`). O mux ainda segura `g_mux_lock` durante todo esse tempo.

**Justificativa.** Cancelar durante o sync ou o mux de um filme longo espera a etapa inteira, e o job pode publicar a saída depois de o usuário cancelar ou excluir (ST-02).

**Solução.** Um `CancelToken` passado a todas as funções longas, consultado a cada pacote/segmento/bloco. Passar `keep` também para `sample_uniform`. No mux, checar antes do `publish` e abortar removendo o staging. No preview, aceitar token por requisição para que trocar de faixa cancele a anterior.

**Aceite.** Para cada etapa (decode de áudio, cenas, matching, uniforme, sync, legendas, encode, remux, preview), pedir cancelamento no meio de um arquivo de 2 h: p95 do intervalo entre o pedido e o retorno do worker < 2 s em cinco repetições; nenhum arquivo publicado; staging e diretório de trabalho removidos; CPU do processo volta ao repouso em até 3 s.

## MTR-06 — PCM integral e cópias no áudio; `lowMemory` sem efeito (E02, P1)

**Evidência.**
- `extract_audio` acumula todo o PCM em `result.pcm` (`audio.cpp:426-427`) e aloca um vetor por quadro em `convert` (`audio.cpp:421`).
- Em `run_job_with`, `extracted_ref` vive até o fim da função (`job.cpp:312`), mantendo o PCM da referência durante matching, sync e mux sem uso posterior.
- `write_wav` monta todo o arquivo num `std::vector<unsigned char>` antes de gravar (`wav.cpp:61-77`).
- `audio_bounds_file` relê o WAV recém-escrito (`wav.cpp:187-191`), com bytes e amostras ao mesmo tempo (`wav.cpp:92-150`).
- `sync_audio` mantém `foreign`, `concatenated`, a cópia `final_pcm = concatenated` (`audio.cpp:545`) e os bytes de `write_wav`.
- `lowMemory` só aparece em `config.cpp:99,156`; a UI Pro o oferece (`new-job.tsx:307`).

**Justificativa (estimativa).** Episódio de 45 min (518 MB por faixa PCM): no fim do sync coexistem PCM da referência, estrangeiro, `concatenated`, `final_pcm` e bytes do WAV, ≈ 2,6 GB. Para 2 h, ≈ 6,9 GB. Com dois jobs simultâneos, o dobro.

**Solução.** Em ordem de risco crescente: (1) liberar `extracted_ref.pcm` logo após a gravação e calcular os limites em memória antes de soltar o PCM; (2) mover em vez de copiar `concatenated` para `final_pcm`; (3) `write_wav` em streaming com buffer fixo; (4) `sync_audio` processando segmento a segmento e gravando incrementalmente. Para `lowMemory`, ou ele passa a selecionar o caminho em streaming, ou sai da UI.

**Aceite.**
- Arquivo de 2 h, s16 estéreo 48 kHz: pico de private bytes da etapa de áudio ≤ 1,25 × 1,38 GB (um PCM completo), em cinco repetições.
- Tempo da etapa ≤ 105% da mediana do baseline.
- 37 casos de paridade de áudio e 12 limites WAV com amostras idênticas.
- `lowMemory` tem efeito medido no pico, ou não aparece na UI nem no `JobConfig` exportado.

## MTR-07 — Caminhos com acento e longos (E16, P1)

**Evidência.** Os arquivos auxiliares são abertos com fluxos estreitos sobre texto UTF-8: `read_all`/`write_wav` (`wav.cpp:31,78`), `file_sha256`/`save_anchors`/`load_anchors` (`cache.cpp:129,169,183`), `subtitles::read/write_text_file` (`subtitles.cpp:165,179`), `.sup` (`audio.cpp:697`), progresso do preview (`mux.cpp:179`), CSV (`job.cpp:486`), recuperação (`store.cpp:230`). `extract_subtitles` cria `fs::path` a partir de `std::string` e volta com `.string()` (`audio.cpp:583,693`). Não há manifesto com `activeCodePage` UTF-8 nem `setlocale` no projeto; `/utf-8` em `core/CMakeLists.txt:35` só afeta a codificação do código-fonte. FFmpeg, SQLite e `MoveFileExW` recebem UTF-8/UTF-16 corretamente, por isso o probe Unicode da fase 0 passa (`15-sequencia-de-implementacao.md:33`) sem cobrir o job.

`ensure_dirs` ignora erros intermediários (`job.cpp:82`) e o retorno é descartado em `job.cpp:307,595`; `wide_path` devolve vazio quando a conversão falha (`job.cpp:61-72`).

**Justificativa.** No MSVC, `std::ofstream(const char*)` converte o nome pelo locale do CRT ("C" por padrão) ou pela página ANSI, não por UTF-8, e limita o nome a `FILENAME_MAX` (260). Consequências prováveis: jobs com saída em pasta como `C:\Vídeos\Séries` falham em "Cannot write WAV"; previews falham para usuários com perfil acentuado, porque o WAV do preview fica em `%APPDATA%` (`mux.cpp:1122,1170`); o cache calcula hash de string vazia quando a leitura falha. Público pt-BR torna isso provável. Classificado como "defeito provável" até haver o teste abaixo.

**Solução.** Um helper único `open_utf8(path, mode)` que converte para UTF-16 e usa `_wfopen`/`std::filesystem::path(std::u8string)`; proibir `std::ifstream(std::string)` no core com uma checagem de CI (grep). Prefixo `\\?\` para caminhos longos. `ensure_dirs` deve devolver erro com `GetLastError` e o job deve falhar em `prepare`.

**Aceite.** Teste de integração com saída em `C:\tmp\vídeos ñandú\` + nome de 240 caracteres e `%APPDATA%` simulado com acento: job e preview concluem; caminho UNC `\\localhost\c$\...` funciona; pasta sem permissão de escrita falha em `prepare` com código `work_dir_failed` e mensagem do sistema.

## MTR-08 — Leituras e decodificações redundantes (E38, P2, hipótese)

**Evidência.** Cada faixa estrangeira abre e lê o contêiner inteiro (`job.cpp:323-338` → `audio.cpp:431`); `extract_subtitles` lê o estrangeiro inteiro de novo (`audio.cpp:636`); cada WAV é gravado e relido em seguida para os limites (`job.cpp:315,331`), relido no sync (`audio.cpp:513`) e no encode (`mux.cpp:393`). A amostragem uniforme chama `grab_frame` para a referência e para cinco candidatos por amostra (`uniform.cpp:192,225`; `candidates = 5` em `visual.hpp:139`), e cada `grab_frame` abre o arquivo, faz `find_stream_info` e busca (`grab.cpp:57`). A versão anterior pedia apenas "contabilizar bytes"; agora os passes estão identificados.

**Justificativa (estimativa).** Para referência e estrangeiro de 2,5 GB, uma faixa, legendas presentes e cache ligado: ≈ 25 GB lidos (2 decodes de cena, 4 hashes, 2 extrações de áudio, 1 passe de legendas, 1 remux) contra ≈ 7,5 GB no mínimo teórico (ler cada entrada uma vez para análise e a referência uma vez no remux). Ver tabela em [benchmarks.md](benchmarks.md).

**Solução, condicionada à medição.** (1) Após MTR-02, o hash deixa de ser o maior volume. (2) Extrair todas as faixas estrangeiras e as legendas num único passe de demux. (3) Calcular limites no PCM em memória antes de gravar. (4) Reutilizar um `AVFormatContext` aberto entre grabs da amostragem uniforme. Cada mudança só entra se o JSON de perfil mostrar redução de bytes e de tempo sem alterar goldens.

**Aceite.** Bytes lidos por job (contador do processo) caem ≥ 40% no caso de referência; tempo total não piora; 34 CSVs de segmentos, 36 casos de âncoras e 71 streams de legenda idênticos.

## MTR-09 — Quadros retidos no matching e threads automáticas (E08, P2)

**Evidência.** Cada quadro de cena guarda `match` 640×360 em escala de cinza (`visual.cpp:15-16`, `scene.cpp:309`) e é empurrado para `result_->frames` (`scene.cpp:318`); as duas listas vivem até `find_anchors` (`job.cpp:163-170`). Com `similarityThreshold >= 0` (padrão 4), cada quadro também gera RGB, pHash e um PNG completo só para obter o tamanho (`scene.cpp:311-316`). Decoders usam `thread_count = 0` (`scene.cpp:136`, `grab.cpp:73`).

**Justificativa.** 230.400 B por quadro: 1.000 cenas por vídeo ≈ 230 MB, 2 vídeos ≈ 460 MB, aceitável para um job. O PNG por quadro em 4K é custo de CPU plausível. Threads automáticas por decoder somadas a jobs paralelos podem exceder os núcleos; não há medição.

**Solução.** Medir antes. Se o PNG dominar, calcular o tamanho com compressão rápida equivalente apenas se a paridade de `filter_similar` se mantiver (o tamanho é critério de desempate do legado), ou calcular só para quadros que entram em `initial` (o filtro só consulta quadros casados, `visual.cpp:280-313`). Definir `thread_count` a partir de um orçamento global quando concorrência > 1.

**Aceite.** Perfil por subetapa (decode, filtro, cinza, pHash, PNG, matchTemplate) em 1080p e 4K; qualquer mudança mantém os 36 casos de âncoras idênticos e reduz o tempo de matching ≥ 15% ou o pico ≥ 20% sem piorar o outro eixo mais de 5%.

## MTR-10 — Preview: arquivo parcial, faixa errada, serialização e retenção (E05, E31, E39, P1)

**Evidência.**
- O preview escreve direto em `request.output` (`mux.cpp:1202-1230`) com `movflags=faststart`; em falha, `cleanup` remove WAV, M4A e progresso, mas não o MP4 parcial (`mux.cpp:1126-1130`).
- `preview_is_ready` aceita qualquer arquivo > 1 KiB (`main.rs:400-402`). `peek_preview` declara pronto um MP4 ainda em escrita (`main.rs:471-473`), e `generate_preview` devolve `ok` com esse arquivo quando o core falhou (`main.rs:547-556`). Depois disso, a geração sempre responde "cached" (`main.rs:510-517`).
- `find_job_preview` aceita qualquer `{id}-*.mp4` (`main.rs:419-430`); `peek_preview` usa isso como fallback (`main.rs:474-476`), então a faixa A aparece selecionada tocando o áudio da faixa B. O payload em cache não traz o mapa de clipes (`main.rs:447-449`), necessário para UX-01.
- `preview` e `mux` compartilham `g_mux_lock` (`mux.cpp:709,1039`); a serialização do mux é decisão registrada (`15-sequencia-de-implementacao.md:18`), mas o preview herda a espera: o Rust grava "1% extract" (`main.rs:536`) e a barra fica parada enquanto um job faz mux.
- Duas chamadas para a mesma faixa não são deduplicadas; a segunda apaga e regrava o arquivo (`mux.cpp:1202`).
- Só H.264, MPEG-4 Part 2 e MJPEG são aceitos (`mux.cpp:1062-1066`): referências HEVC nunca têm preview.
- A pasta `preview` só é limpa ao excluir o job (`main.rs:252-265`); `retentionDays` não é usado (E36).

**Solução.** Gravar em `*.as-tmp.mp4` e publicar com `MoveFileExW` no fim, junto com um `*.json` lateral contendo `clips`, faixa e versão. `preview_is_ready` passa a exigir o JSON lateral. Remover o fallback para outra faixa. Lock próprio do preview, ou nenhum, se a análise de reentrância do mux mostrar que só o `av_log_set_level` global exige serialização. Mapa `output → futuro` no Rust para deduplicar, com cancelamento ao trocar de faixa. Retenção por idade/tamanho ligada a `retentionDays`. Para HEVC, decidir entre mensagem clara de não suportado ou proxy recodificado com orçamento de CPU explícito.

**Aceite.**
- Matar o core no meio do preview não deixa arquivo que `peek_preview` declare pronto; nova geração recomeça do zero.
- Pedir a faixa B nunca devolve arquivo da faixa A (teste com duas faixas e preview só da A).
- Com um job em mux, o preview mostra progresso real ou estado "aguardando" em ≤ 1 s.
- Duas chamadas simultâneas para a mesma faixa produzem uma única execução do core.
- Pasta `preview` respeita o limite configurado após 20 previews.

## MTR-11 — Erros engolidos em legendas, CSV e cache (E37, P2)

**Evidência.** `if (extracted.ok) { ... }` sem `else` (`job.cpp:449-459`): falha em legenda gera job `completed` sem legendas e sem registro. O CSV é aberto e gravado sem checagem (`job.cpp:485-487`). `cache_error` é descartado (`job.cpp:360-361`).

**Solução.** Acumular avisos (`warnings[]`) no checkpoint e no resultado; falha de legenda vira aviso visível na UI ou erro, conforme política documentada; falha ao gravar CSV pedido falha a etapa `extract`.

**Aceite.** Legenda corrompida injetada: job conclui com aviso `subtitles_failed` exibido no diagnóstico; CSV em pasta sem permissão: job `failed` com código `csv_failed`.

## MTR-12 — Semântica de mídia e qualidade (E24, P2)

**Evidência.** O áudio sincronizado é sempre decodificado e reprocessado por `atempo`, então não existe cópia de bitstream do áudio estrangeiro; o codec padrão `aac` 192k (`types.ts:213-214`) aplica uma geração de perda, enquanto `copy` grava PCM (WAV no MKV). MP4 com legenda de texto falha o job inteiro (`mux.cpp:718-727`). Legendas bitmap (PGS/VobSub) são pacotes concatenados em `.sup` (`audio.cpp:642-645,696-701`) sem cabeçalho de segmento PGS nem remapeamento de tempo. O mux tenta de novo sem anexos se a primeira tentativa falhar (`mux.cpp:775-781`). A spec registra que UIDs/tags do mkvmerge não são reproduzidos (`15-sequencia-de-implementacao.md:18`).

**Solução.** Documentar na UI a matriz "o que é copiado / recodificado / descartado"; oferecer FLAC como opção sem perda; em MP4, descartar legendas de texto com aviso em vez de falhar, ou converter para `mov_text`; validar `.sup` gerado com um demuxer `sup` e, se inválido, mantê-lo fora do mux com aviso até haver remapeamento real.

**Aceite.** Matriz de formatos versionada com um caso de fixture por linha; cada job registra em `preservation` o que foi recodificado ou descartado e a UI mostra isso no histórico; `.sup` gerado abre no demuxer `sup` do FFmpeg ou não é incluído.

## MTR-13 — WAV acima de 4 GiB (E45, P3)

**Evidência.** `data_size` e o tamanho RIFF são `uint32_t` (`wav.cpp:60,64`) sem teste de limite.

**Solução.** Recusar com erro claro acima de 4 GiB ou gravar RF64 (o leitor já aceita a assinatura, `wav.cpp:96`).

**Aceite.** PCM sintético de 6,5 h: erro `wav_too_large` ou RF64 lido de volta com o mesmo número de amostras.

---

## Removido desta auditoria

- **Renumerados:** antigo MTR-01 → MTR-05; MTR-02 → MTR-06; MTR-03 → MTR-04; MTR-04 → MTR-03 (P0); MTR-05 → MTR-10 (causa corrigida: o preview já é serializado); MTR-06 → MTR-09 (P1 → P2); MTR-08 → MTR-08 (P1 → P2, hipótese). MTR-01, MTR-02, MTR-07, MTR-11, MTR-12 e MTR-13 são novos ou vieram de E16, E24 e E45.
- **Antigo MTR-07 (SQLite global serializa operações):** a serialização é adequada à frequência de escrita; os defeitos reais de persistência estão em ST-04. Não há evidência de contenção que justifique WAL.
- **Antigo MTR-09 (progresso e limites):** progresso foi para UX-05; limites de threads para MTR-09.

## Hipóteses que não são decisões

- PCM em blocos precisa preservar o comportamento do `atempo` nas bordas de segmento; validar contra os 37 casos.
- Reduzir `thread_count` pode piorar job único em CPU grande; decidir só com a varredura de concorrência de [benchmarks.md](benchmarks.md).
- Recodificar não deve ser usado para ganhar throughput.
