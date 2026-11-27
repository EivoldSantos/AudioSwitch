# Achados consolidados

Catálogo único de achados. Os relatórios por domínio ([motor](auditoria-motor.md), [estabilidade](auditoria-estabilidade.md), [UI/UX](auditoria-ui-ux.md)) detalham evidência, justificativa, solução e critério de aceite de cada ID. O [plano](plano-melhorias.md) agrupa os IDs em entregas ordenadas.

Referências `arquivo:linha` apontam para o commit `1387520` com a árvore de trabalho de 27/11/2026 (as alterações não commitadas não tocam `core/` nem `src-tauri/src/main.rs`). Linhas podem mudar; a função citada é a âncora estável.

## Legenda

- **Confirmado:** o defeito existe como descrito na versão anterior.
- **Corrigido:** existe, mas a descrição, o escopo ou a solução anterior estavam imprecisos; a linha abaixo é a versão válida.
- **Novo:** não constava da auditoria anterior.
- **Defeito** é comportamento demonstrável pela leitura do código. **Hipótese** é custo plausível que exige medição antes de mudar código. **Lacuna** é ausência de evidência de validação.

## Catálogo

| ID | Prio. | Achado (evidência principal) | Tipo | Veredito | Detalhe |
|---|---:|---|---|---|---|
| E04 | P0 | `job.cpp:470` força `overwrite || true` no mux; `job.cpp:545` força `overwrite = true` em toda retomada, pulando o teste de `job.cpp:273`. `publish` (`commit.cpp:108-109`) então usa `MOVEFILE_REPLACE_EXISTING`. | defeito | corrigido | MTR-03 |
| E17 | P0 | O diretório `.audioswitch-work/<id>` (`job.cpp:54-59`) com `ref.wav`, `foreign-N.wav`, `synced-N.wav` e legendas nunca é removido: não há limpeza em sucesso, falha, cancelamento ou exclusão. A versão anterior dizia o oposto. | defeito | corrigido | MTR-01 |
| E27 | P0 | `cache.cpp:128-135` (`file_sha256`) lê o arquivo de mídia inteiro para a RAM (cópia dupla via `ostringstream::str`) e calcula SHA-256 em uma thread. `cache_key` faz isso para referência e estrangeiro; roda em `load_anchors` e de novo em `save_anchors`, que é chamado mesmo com `useCache=false` (`job.cpp:349,361`). | defeito | novo | MTR-02 |
| E01 | P1 | Cancelamento existe na extração de áudio (`audio.cpp:388-462`) e de cenas (`scene.cpp:390`), mas falta em `find_anchors`, em `sample_uniform` (chamado sem `ProgressFn` em `job.cpp:210`), `sync_audio`, `extract_subtitles`, `encode_wav`, `remux`, `preview` e no hash do cache. | defeito | corrigido | MTR-05 |
| E02 | P1 | PCM integral e cópias: `extracted_ref` mantém o PCM da referência durante todo o job (`job.cpp:312`); `write_wav` duplica o buffer em bytes (`wav.cpp:61-77`); `sync_audio` mantém estrangeiro, `concatenated`, `final_pcm` e bytes ao mesmo tempo (`audio.cpp:512-556`). `lowMemory` só é lido/serializado (`config.cpp:99,156`) e é exibido na UI Pro (`new-job.tsx:307`). | defeito | confirmado | MTR-06 |
| E03 | P1 | Laços `av_read_frame(...) >= 0` tratam qualquer erro como EOF em `audio.cpp:431,636` e `mux.cpp:393,538,633,956,989,1267`; seguem para flush/trailer/publicação. `scene.cpp:381-383` e `grab.cpp:192-193` já distinguem EOF. | defeito | confirmado | MTR-04 |
| E05 | P1 | Preview roda em `spawn_blocking` fora do limite de jobs (`main.rs:539`), mas disputa o mesmo `g_mux_lock` do mux de jobs (`mux.cpp:709,1039`); fica parado em "1%" enquanto um mux roda. Não há deduplicação por arquivo nem cancelamento. | defeito | corrigido | MTR-10 |
| E31 | P1 | Preview grava direto no caminho final (`mux.cpp:1202-1230`) e não remove o MP4 parcial em falha (`mux.cpp:1126-1130`). `preview_is_ready` aceita qualquer arquivo >1 KiB (`main.rs:400-402`): durante a escrita, `peek_preview` já o declara pronto, e em erro `generate_preview` devolve sucesso (`main.rs:547-556`). `find_job_preview` devolve o preview de outra faixa do mesmo job (`main.rs:419-430,474-476`). | defeito | novo | MTR-10 |
| E16 | P1 | Arquivos temporários e auxiliares são abertos com `std::ifstream/ofstream` sobre `std::string` UTF-8 (`wav.cpp:31,78`, `cache.cpp:129,169,183`, `subtitles.cpp:165,179`, `audio.cpp:697`, `mux.cpp:179`, `job.cpp:486`, `store.cpp:230`) e `fs::path` é construído de string estreita (`audio.cpp:583,693`). Sem manifesto UTF-8 nem `setlocale`, o MSVC converte pela página de código ANSI/locale "C": caminhos com acento (pasta de saída ou perfil do usuário) e caminhos >260 caracteres devem falhar. `ensure_dirs` ignora erros (`job.cpp:82,307,595`). | defeito provável | corrigido | MTR-07 |
| E06 | P1 | `resume_job` (`main.rs:194-206`), usado também por `retry_job` e `approve_review`, roda fora do scheduler e do limite de concorrência, não verifica se o ID já está em `running` e mantém o `invoke` pendente até o job terminar. O ID só fica preso em `running` em erro de join/bridge (`??` em `main.rs:202`), não em envelope `ok:false`. `queue.tsx:28-33` não tem `try/catch`. | defeito | corrigido | ST-01 |
| E32 | P1 | Pausar ou cancelar job que não está rodando grava comando em memória (`job_api.cpp:106`) que nunca é consumido; a próxima retomada para de novo em `prepare` (`job.cpp:225-238,282`). Excluir job em execução remove o ID de `running` na hora (`main.rs:273`), liberando vaga enquanto o worker continua e pode publicar a saída depois da exclusão. | defeito | novo | ST-02 |
| E35 | P1 | IDs de job do lote são o código `SxxExx` (`pairing.cpp:100,124`, `main.rs:182-183`). Dois lotes com `S01E01` colidem: `upsert` sobrescreve a linha (`store.cpp:90-95`), e preview (`{id}-*.mp4`) e diretório de trabalho são compartilhados. | defeito | novo | ST-03 |
| E07 | P1 | Botões de `new-job.tsx:326-327` não ficam desabilitados durante `engineAction`; clique duplo cria dois jobs. `uuid_like` usa milissegundos (`main.rs:563-570`) e pode repetir ID. | defeito | confirmado | UX-03, ST-03 |
| E14 | P1 | `store::open` grava `g_path` antes do schema (`store.cpp:58`) e não fecha a conexão se `CREATE TABLE` falha (`store.cpp:65-66`); a reabertura do mesmo caminho retorna sucesso (`store.cpp:42-45`). `run_batch` ignora `open` (`job.cpp:597`); `save_row` descarta erro de `upsert` (`job.cpp:143-144`); `job_control` também (`job_api.cpp:121-122`). | defeito | confirmado | ST-04 |
| E34 | P1 | `recover_interrupted` marca como `completed` todo job interrompido cujo arquivo de saída exista e não esteja vazio (`store.cpp:228-231`). Em sobrescrita ou retomada, o arquivo antigo faz um job inacabado parecer concluído. | defeito | novo | ST-05 |
| E29 | P1 | O preview é uma montagem de 6 clipes de 10 s (`preview_select.hpp:10-11`), e o core devolve o mapa de clipes (`mux_api.cpp:137-148`). A UI ignora esse mapa: `maxTime` passa a ser a duração do preview (`diagnostics.tsx:52,375-377`), `seekTo` limita o tempo de âncora à duração do vídeo (`:197-201`) e "Adicionar" cria âncora com o tempo do preview como se fosse tempo da referência (`:338-341`). | defeito | novo | UX-01 |
| E30 | P1 | `loadStatus` é capturado com `undo` antigo pelo `setInterval` (`diagnostics.tsx:87-102`, deps `[jobId]`): a cada 1 s as âncoras editadas e ainda não recalculadas são trocadas pelas persistidas. A chave da linha inclui `item.ref` (`:418`), então digitar no campo remonta a linha e tira o foco a cada tecla. | defeito | novo | UX-02 |
| E36 | P1 | Opções exibidas na UI e ignoradas pelo motor: legenda externa (`new-job.tsx:183`, `config.cpp:58`, sem uso em `job.cpp`), `lowMemory`, `maxWorkers`, `qcDir`, `uniformRefAspect/ForeignAspect`; `retentionDays` e `cachePath` das Configurações não são lidos em lugar algum. | defeito | novo | ST-12 |
| E18 | P1 | Lote de 100 itens, reinício no meio da fila e execução prolongada não têm evidência. Absorve o antigo E26 (duplicado). | lacuna | confirmado | ST-10 |
| E19 | P1 | O player com proxy não foi exercitado dentro do WebView2 (`15-sequencia-de-implementacao.md:144`). | lacuna | confirmado | UX-14 |
| E08 | P2 | Cada quadro de cena retém imagem 640×360 (230.400 B) até o fim do matching (`visual.cpp:15-16`, `scene.cpp:309,318`), e cada quadro é codificado em PNG só para medir tamanho (`scene.cpp:315`). Decoders usam `thread_count = 0` (`scene.cpp:136`, `grab.cpp:73`). Oversubscription em concorrência >1 é hipótese. | defeito + hipótese | confirmado | MTR-09 |
| E38 | P2 | Passes redundantes: demux completo do estrangeiro por faixa (`job.cpp:323-338`) e outro para legendas (`audio.cpp:636`); WAV gravado e relido para limites (`job.cpp:315,331`, `wav.cpp:187-191`), relido no sync e no encode; amostragem uniforme reabre o arquivo a cada quadro (`uniform.cpp:192,225`, `grab.cpp:57`). | hipótese | corrigido (antigo MTR-08) | MTR-08 |
| E37 | P2 | Falha de `extract_subtitles` é descartada e o job conclui sem legendas e sem aviso (`job.cpp:449-459`); escrita do CSV não é verificada (`job.cpp:485-487`); erro de cache é ignorado (`job.cpp:360-361`). | defeito | novo | MTR-11 |
| E39 | P2 | Previews só aceitam vídeo H.264/MPEG-4/MJPEG (`mux.cpp:1062-1066`); não há retenção nem limpeza da pasta `preview` fora da exclusão do job (`main.rs:252-265`). | defeito | novo | MTR-10 |
| E24 | P2 | Semântica de mídia: o codec padrão `aac` (`types.ts:213`) recodifica o áudio sincronizado; saída MP4 com legenda de texto falha o job (`mux.cpp:718-727`); legendas bitmap são concatenadas cruas em `.sup` sem remapeamento (`audio.cpp:642-645,696-701`); UIDs/tags do mkvmerge não são reproduzidos. | defeito + lacuna | corrigido | MTR-12 |
| E33 | P2 | Comandos Tauri síncronos (`job_list`, `job_status`, `peek_preview`, `preview_progress`, `list_preview_tracks`, `start_job`, `delete_job`, `recalculate_review`) rodam na thread principal. A UI chama `job_list` a cada 1 s (`state.tsx:142`), `job_status` a cada 1 s (`diagnostics.tsx:100`), `peek_preview` a cada 400 ms e `preview_progress` a cada 250 ms; o worker chama `job_list` a cada 400 ms (`main.rs:83-86`). Cada lista carrega todas as linhas com checkpoint. Absorve o antigo E09. | defeito + hipótese | corrigido | ST-06 |
| E23 | P2 | O progresso do job é um mapa fixo por etapa (`types.ts:281-296`), não progresso nativo; matching e áudio podem ficar minutos parados no mesmo percentual. O antigo critério "400 ms do scheduler" não mede progresso. | defeito | corrigido | UX-05 |
| E46 | P2 | Na revisão não há como ouvir a sincronização proposta: o preview só toca faixas existentes (`main.rs:381-397`); a faixa estrangeira é tocada sem sincronia sobre os clipes da referência. | lacuna funcional | novo | UX-06 |
| E10 | P2 | `inspect` aplica o resultado do probe sem conferir se o caminho ainda é o selecionado (`new-job.tsx:38-51,101-106`). | defeito | confirmado | UX-04 |
| E12 | P2 | Linha do tempo `role="img"` contém botões (`diagnostics.tsx:393-397`); linhas com `tabIndex` e clique, só uma reage a Enter (`:403,419,443`). O atalho global de Espaço (`:165-176`) impede ativar botões com Espaço na tela. Linhas focáveis não têm estilo de foco (`style.css:20-23`) e marcadores têm 8 px (`style.css:138-140`). | defeito | corrigido | UX-07 |
| E11 | P2 | `AssignDialog` (`main.tsx:33-53`) e `ConfirmJobDelete` (`widgets.tsx:52-68`) não movem, prendem nem devolvem o foco; o primeiro não fecha com Escape. | defeito | confirmado | UX-08 |
| E22 | P2 | `Kebab` (`widgets.tsx:6-35`) usa `role="menu"` sem setas, sem mover foco para o menu e sem devolvê-lo ao botão. | defeito | confirmado | UX-09 |
| E21 | P2 | Janela sem tamanho mínimo (`tauri.conf.json:13`); tabelas sem região de rolagem (`style.css:93-94`); nomes longos na tabela do lote não quebram. DPI 125–200% não validado. Absorve o antigo E13. | defeito + lacuna | corrigido | UX-10 |
| E47 | P2 | Modo single não oferece "sobrescrever" (`new-job.tsx:210,259` só no lote) e "Procurar" da saída abre diálogo de abrir arquivo (`new-job.tsx:54-57`), impedindo escolher arquivo novo. | defeito | novo | UX-11 |
| E20 | P2 | `localStorage` sem versão nem validação de forma (`storage.ts:12-19,55-69`); `setItem` sem `try` em `useEffect` (`state.tsx:116-120`) e nenhum `ErrorBoundary` (`main.tsx:141`): cota cheia ou dado malformado derruba a árvore. | defeito | corrigido | ST-11 |
| E48 | P2 | Toda a árvore re-renderiza a cada 1 s (nova lista em `setQueue`) e a cada `timeupdate` do vídeo (`diagnostics.tsx:374`), incluindo tabelas com um `<input>` por âncora. | hipótese | novo | UX-13 |
| E44 | P2 | `assetProtocol.scope` é `["**"]` (`tauri.conf.json:16`) e `read_text_file`/`write_text_file` aceitam qualquer caminho (`main.rs:126-134`). | risco | novo | UX-15 |
| E42 | P3 | Textos crus na UI: resultado do histórico (`history.tsx:82`), "segment" (`diagnostics.tsx:405`), origem e etapa sem tradução; `finishedAt` sempre vazio (`state.tsx:75,91`) porque `row_json` não expõe `created_at/updated_at` (`store.cpp:285-292`). | defeito | corrigido (antigo UX-09) | UX-12 |
| E15 | P3 | As 29 exports que devolvem JSON usam `guarded` com `catch (...)` (`json_util.hpp:28-38`) e a ponte libera a string após o parse (`lib.rs:43-51`). Resta só a perda da mensagem original da exceção. | risco menor | corrigido (P1→P3) | ST-09 |
| E45 | P3 | `write_wav` usa tamanho `uint32` (`wav.cpp:60`) sem checagem: acima de ~6,2 h a 48 kHz estéreo o cabeçalho fica inválido. | defeito | novo | MTR-13 |

## Removidos da versão anterior

| ID antigo | Motivo |
|---|---|
| E09 | Fundido em E33. Respostas fora de ordem só regridem o estado por até 1 s porque cada resposta é a lista completa; o custo real está na thread principal e no volume de dados. |
| E13 | Fundido em E21. |
| E25 | Obsoleto. `README.md:5` já declara fases 0–6 implementadas e a fase 7 com aceite em Windows limpo pendente, em acordo com `15-sequencia-de-implementacao.md`. |
| E26 | Duplicado de E18. |
| Afirmação de contraste insuficiente (antigo UX-10) | Os pares principais passam WCAG AA: texto `#f5f1fa` sobre painel `#1b1821` ≈ 15,8:1; `.muted` `#c4b8cd` ≈ 9,3:1; botão primário ≈ 6,5:1; botão de perigo ≈ 7,2:1; contorno de foco `#cbabff` ≈ 9:1. Fica só a verificação em runtime (UX-10). |
| Spam de `aria-live` (antigo UX-08) | Sem base no código: a região `aria-live` do painel de progresso muda texto só na troca de etapa, e `<progress>` não está em região viva. |

## Conclusões

1. Os três P0 são baratos de corrigir e afetam todo job: temporários de ~1,5 GB por episódio de 45 min deixados ao lado da saída (E17), pico de RAM de duas vezes o tamanho de cada arquivo de mídia no hash do cache (E27) e sobrescrita forçada (E04). Devem vir antes de qualquer otimização.
2. A fila tem defeitos de máquina de estados que não dependem de carga: retomada fora do scheduler (E06), comandos obsoletos (E32), IDs que colidem (E35, E07), persistência que falha em silêncio (E14) e recuperação que marca concluído o que não terminou (E34).
3. A tela de diagnóstico tem dois defeitos funcionais que tornam a revisão de âncoras não confiável: a montagem do preview tratada como linha do tempo completa (E29) e as edições sobrescritas a cada segundo (E30).
4. As metas de desempenho continuam sem baseline medido. As estimativas analíticas de [benchmarks.md](benchmarks.md) mostram onde medir primeiro: hash do cache, PCM integral e passes de leitura redundantes.
