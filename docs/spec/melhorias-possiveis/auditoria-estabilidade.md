# Estabilidade, fila, concorrência e arquitetura

## Escopo

Ciclo de vida de jobs entre UI (`apps/desktop/src`), ponte Tauri (`src-tauri/src/main.rs`) e core (`job.cpp`, `job_api.cpp`, `store.cpp`). Leitura estática; nada executado.

## Como a fila funciona hoje

- **Enfileirar:** `start_job` → `enqueue_one` grava `queued` no SQLite e chama `pump_queue` (`main.rs:156-192`).
- **Executar:** uma thread chama `pump_queue` a cada 400 ms (`main.rs:82-87`). Ela lista todos os jobs, escolhe os `queued` até o limite `concurrency` e cria uma `std::thread` por job, que chama `job_run` e remove o ID de `running` ao terminar (`main.rs:48-80`).
- **Controlar:** pausa e cancelamento são comandos em memória (`store.cpp:244-247`) lidos por `halt_if_requested` entre etapas (`job.cpp:225-239`). `job_control` também ajusta o status no banco para jobs parados (`job_api.cpp:97-128`).
- **Retomar, tentar de novo e aprovar revisão:** os três chamam `resume_job` (`main.rs:194-206,306-314`), que roda o job dentro do próprio comando assíncrono.

---

## ST-01 — Retomada roda fora do scheduler (E06, P1)

**Evidência.** `resume_job` insere o ID em `running` (`main.rs:198`) sem testar o retorno de `insert` e roda `job_resume` em `spawn_blocking` (`main.rs:200`). Isso não passa pelo limite de `pump_queue`; o `invoke` fica pendente até o job terminar. Na UI: `onApprove` só navega para a fila quando o render acaba (`diagnostics.tsx:302-313`); `History.retry` idem (`history.tsx:21-27`); `Queue.run` não tem `try/catch` (`queue.tsx:28-33`), então uma rejeição vira promessa não tratada e a lista não é atualizada. O ID só fica preso em `running` quando há erro de join ou da ponte (`??` em `main.rs:202`); envelopes `ok:false`, como `invalid_state`, não deixam ID preso. A versão anterior generalizava o vazamento.

Clique duplo em "Aprovar" (o botão só desabilita depois do próximo `refreshJobs`) ou retomar pela fila e pelo diagnóstico ao mesmo tempo inicia dois `run_job_with` com o mesmo ID, o mesmo diretório de trabalho e o mesmo staging.

**Solução.** Retomar passa a ser "reenfileirar": `job_resume` grava `queued` mantendo checkpoint e uma marca `resume=true`, e `pump_queue` executa respeitando o limite. O comando volta na hora com o novo status. Se a execução direta for mantida, usar guarda RAII que remove o ID em qualquer saída e recusar quando `insert` devolver `false`.

**Aceite.**
- Com `concurrency=1` e um job rodando, aprovar outro deixa-o `queued` até a vaga abrir.
- Dez cliques em "Aprovar" em 1 s produzem uma execução (contagem de linhas `analyzing` no log e um único staging).
- O comando de retomada responde em < 200 ms; a UI navega imediatamente.
- Falha simulada da ponte (panic em `spawn_blocking`) não deixa o ID em `running`; nova tentativa funciona sem reiniciar.

## ST-02 — Comandos de controle obsoletos e exclusão de job em execução (E32, P1)

**Evidência.**
- `job_control` sempre chama `request_command` (`job_api.cpp:106`). Para job `queued`, `paused` ou `interrupted` o status muda no banco, mas o comando fica no mapa porque nenhum worker o consome. Na retomada, `halt_if_requested(prepare)` (`job.cpp:282`) encontra `pause` ou `cancel` e encerra de novo. Pausar um job enfileirado e retomá-lo pausa outra vez; tentar de novo um job cancelado enquanto enfileirado cancela outra vez. `allow_write` só limpa comandos no `enqueue` (`store.cpp:264-268`).
- Cancelar durante etapa sem ponto de checagem grava `cancelling` (`job_api.cpp:114-115`), mas o próximo `save_row` do worker sobrescreve com `rendering`/`publishing` até o próximo `halt`.
- `delete_job` remove o ID de `running` imediatamente (`main.rs:273`). O worker continua até o próximo ponto de checagem; `pump_queue` já pode iniciar outro job, excedendo o limite. Se a exclusão ocorrer durante sync ou mux, a saída é publicada depois da exclusão, inclusive depois de o usuário pedir "apagar a saída". `g_deleted` torna os `upsert` posteriores silenciosos (`store.cpp:83`).

**Solução.** Consumir ou limpar o comando no `job_control` quando o job não estiver em execução (a ponte sabe disso pelo conjunto `running`) e no início de `resume_job`. Não sobrescrever `cancelling` com estados não terminais (`save_row` consulta o comando pendente). Na exclusão de job ativo: marcar `cancelling`, esperar o worker sair (com MTR-05 isso é rápido) e só então apagar a linha, os arquivos e liberar a vaga.

**Aceite.**
- Pausar job `queued` e retomar: o job passa de `prepare` sem nova pausa.
- Cancelar job `queued`, tentar de novo: executa.
- Excluir job em mux com "apagar saída": nenhum arquivo de saída existe 10 s depois; o número de workers nunca passa de `concurrency` (contador instrumentado).
- Teste de propriedade com sequência aleatória de pause/cancel/resume/delete em 3 jobs: nenhum estado final fora da máquina de estados de ST-07.

## ST-03 — IDs de job não são únicos (E35, E07, P1)

**Evidência.** No lote, o ID é o código do episódio: `pair.id = item.first` (`pairing.cpp:124`), vindo da regex `SxxExx` (`pairing.cpp:91-96`), atribuído como `jobId` em `main.rs:182-183`. Em jobs avulsos, `uuid_like` usa milissegundos (`main.rs:563-570`). `upsert` faz `ON CONFLICT(id) DO UPDATE` (`store.cpp:90-95`) e `enqueue_job` chama `allow_write` (`job.cpp:518`). Enfileirar duas séries com `S01E01`, ou a mesma pasta duas vezes, sobrescreve a linha anterior (inclusive concluída), mistura previews `{id}-*.mp4` (`main.rs:463`) e compartilha `.audioswitch-work\S01E01`.

**Solução.** ID opaco gerado no core (UUID v4 ou ULID) para todo job; `SxxExx` vira campo `episode` exibido na UI. `enqueue_job` recusa ID existente (`INSERT` sem `ON CONFLICT`) em vez de sobrescrever.

**Aceite.** Enfileirar a mesma pasta de lote duas vezes cria 2×N linhas distintas; histórico anterior preservado; 1.000 jobs avulsos criados em laço apertado têm IDs distintos; previews de jobs diferentes nunca se misturam.

## ST-04 — Persistência SQLite que falha em silêncio (E14, P1)

**Evidência.** `store::open` grava `g_path = path` (`store.cpp:58`) antes do `CREATE TABLE`; em falha, retorna sem fechar nem limpar (`store.cpp:65-66`), e a próxima chamada com o mesmo caminho cai em `if (g_db && g_path == path) return ok` (`store.cpp:42-45`). `run_batch` ignora o resultado de `open` (`job.cpp:597`); `save_row` descarta o erro de `upsert` (`job.cpp:143-144`); `job_control` também (`job_api.cpp:121-122`); `recover_interrupted` não testa `prepare` (`store.cpp:205-208,233-235`). Statements são finalizados à mão; não há tratamento de `SQLITE_BUSY` (conexão única com mutex, então só concorrência entre processos, como app e CLI no mesmo banco, causaria isso).

**Solução.** Em `open`, só gravar `g_path` após o schema e fechar a conexão em qualquer falha. `save_row` devolve `bool`; falha de persistência em transição relevante encerra o job como `failed/store_failed` (se ainda for possível escrever) e sempre aparece no resultado devolvido à UI. RAII para `sqlite3_stmt`. `busy_timeout` explícito.

**Aceite.** Teste com banco somente leitura: `open` falha duas vezes seguidas com o mesmo erro; `run_batch` retorna `store_failed` sem processar pares; disco cheio simulado (VFS de teste) durante `upsert` faz o job terminar com erro visível; nenhum statement aberto após `close` (`sqlite3_next_stmt == nullptr`).

## ST-05 — Recuperação marca concluído o que não terminou (E34, P1)

**Evidência.** `recover_interrupted` (`store.cpp:201-242`) define `completed` para todo job em estado ativo cujo `output` exista e não esteja vazio (`store.cpp:228-231`). O teste não distingue a saída publicada por este job de um arquivo que já existia (sobrescrita ou retomada, que hoje sempre força overwrite, MTR-03).

**Solução.** Gravar no checkpoint um marcador `published` com tamanho e data do arquivo logo após `publish`; recuperar como `completed` só quando o marcador existir e bater com o arquivo. Caso contrário, `interrupted`.

**Aceite.** Matar o app durante a análise de um job cuja saída já existia: após reabrir, o job está `interrupted`. Matar entre `publish` e o `save_row("completed")`: após reabrir, `completed`.

## ST-06 — Comandos síncronos na thread principal e polling pesado (E33, P2)

**Evidência.** No Tauri 2, comandos sem `async` rodam na thread principal, a mesma do loop de eventos da janela. São síncronos: `job_list`, `job_status`, `set_concurrency`, `start_job`, `pause_job`, `cancel_job`, `delete_job`, `recalculate_review`, `list_preview_tracks` (faz até três probes FFmpeg, `main.rs:357-397`), `peek_preview`, `preview_progress`, `path_stat`, `list_media_files`, `read_text_file` e `write_text_file`. A carga recorrente é:

| Origem | Chamada | Período |
|---|---|---|
| `state.tsx:142` | `job_list` (todas as linhas, com `config` e `checkpoint`) | 1 s + a cada evento |
| `diagnostics.tsx:100` | `job_status` | 1 s |
| `diagnostics.tsx:152-156` | `peek_preview` (lista o diretório) | 400 ms até ficar pronto |
| `diagnostics.tsx:236-241` | `preview_progress` | 250 ms durante geração |
| `main.rs:83-86` | `job_list` no worker | 400 ms |

`start_job` em lote chama `enqueue_one` por par, e cada um chama `pump_queue`, que lista o banco inteiro (`main.rs:159-163,179-187`): O(N²) linhas lidas na thread principal para um lote de N. O `setInterval` não espera a chamada anterior, então chamadas se sobrepõem quando o IPC fica lento.

**Solução.** Tornar `async` (com `spawn_blocking`) todo comando que toca disco, FFmpeg ou SQLite. Trocar o polling por eventos: o worker emite `job-event` em cada `save_row` com `{id,status,stage,progress}` e a UI aplica a mudança por ID; `job_list` só na abertura e com paginação, sem `checkpoint` (carregado sob demanda em `job_status`). `pump_queue` acorda por canal (enfileiramento, término) em vez de a cada 400 ms. Enfileirar lote numa transação e chamar `pump_queue` uma vez.

**Aceite.** Com 500 jobs no histórico e 2 jobs ativos: tempo de resposta de clique em botão (input → frame pintado) p95 < 100 ms medido por `PerformanceObserver`/Event Timing no WebView2; nenhuma tarefa longa > 50 ms recorrente por segundo no traço de desempenho; enfileirar lote de 100 em < 1 s.

## ST-07 — Máquina de estados e idempotência (P2)

**Evidência.** Não há tabela de transições. Exemplos: `asStatus` converte status desconhecido em `queued` (`state.tsx:60-66`); `recover_interrupted` procura `queued_render`, estado que nada grava (`store.cpp:207`); `pump_queue` decide com uma lista lida antes do lock (`main.rs:49-56`), então um job que termina muito rápido entre a leitura e o lock pode ser relançado com base no status antigo; `cancelling` pode voltar a `rendering` (ST-02).

**Solução.** Documentar estados e transições legais num único lugar do core (`job_state.hpp`), validar toda escrita contra a tabela e devolver `invalid_transition`. A UI deriva botões habilitados da mesma tabela exportada. `pump_queue` reconfirma o status no banco ao reservar a vaga (`UPDATE ... SET status='starting' WHERE id=? AND status='queued'`).

**Aceite.** Teste de tabela cobre cada par (estado, ação); transição ilegal gera erro de domínio; teste concorrente (3 threads × 1.000 ações) não produz estado fora da tabela nem job executado duas vezes.

## ST-08 — `lock().unwrap()` em mutexes do Rust (P3)

**Evidência.** `main.rs:52,55,76,153,198,203,273` usam `lock().unwrap()`. As seções críticas só manipulam `HashSet` e `usize`, sem código que possa entrar em pânico. Risco baixo; a versão anterior classificava como P2.

**Solução.** `lock().unwrap_or_else(PoisonError::into_inner)` para que um pânico isolado não derrube comandos futuros.

**Aceite.** Pânico injetado numa thread de job não impede `job_list` e `start_job` seguintes.

## ST-09 — Fronteira C ABI (E15, P3)

**Evidência.** As 29 exports que devolvem JSON passam por `guarded` (`json_util.hpp:28-38`), que captura qualquer exceção e devolve envelope; a ponte rejeita NUL (`lib.rs:42`), trata ponteiro nulo (`lib.rs:45-47`) e libera a string depois do parse (`lib.rs:48-49`). Não há exceção conhecida atravessando a fronteira; a versão anterior pedia auditoria como se fosse risco alto. O que resta: `catch (...)` descarta a mensagem (`json_util.hpp:33`), então `json::parse_error`, `out_of_range` de `request.at(...)` e `bad_alloc` aparecem todos como "Native operation failed".

**Solução.** Capturar `std::exception` antes de `...` e incluir `what()` e o tipo na mensagem, limitados em tamanho.

**Aceite.** Requisição JSON inválida e requisição sem `id` retornam mensagens distintas e acionáveis.

## ST-10 — Lote de 100, reinício e execução prolongada (E18, P1, lacuna)

**Evidência.** `run_batch` (`job.cpp:592-625`) é sequencial e usado pela CLI; o desktop usa outro caminho (enfileira um job por par, `main.rs:170-189`). Os registros da fase 5 citam poucos episódios reais. Nenhum teste de lote longo, reinício no meio ou série de memória/handles. ST-03, MTR-01 e MTR-02 tornariam um lote de 100 hoje inviável em disco e RAM; a validação só faz sentido depois deles.

**Aceite.** Desktop e CLI, separadamente: 100 pares (mistura de válidos e 10 com falha injetada) com `concurrency` 1 e 2; 100/100 resultados esperados; falha isolada não afeta os demais; matar o app no item 50 e reabrir retoma sem duplicar nem perder itens; private bytes e handles após o aquecimento não crescem mais de 5% entre os itens 20 e 100; espaço em disco final igual a inicial + saídas.

## ST-11 — Estado da UI em `localStorage` e falhas que derrubam a árvore (E20, P2)

**Evidência.** `read` protege só o `JSON.parse` (`storage.ts:12-19`); a forma não é validada. Um `projects` que não seja array faz `.map/.find` lançar na renderização. `save*` chamam `setItem` sem `try` dentro de `useEffect` (`state.tsx:116-120`); cota cheia lança no efeito. Não há `ErrorBoundary` (`main.tsx:141`), então qualquer erro de renderização deixa a janela vazia. Não existe versão de schema nos dados.

**Solução.** Envelope `{v, data}` por chave com migração e validação de forma (descartando itens inválidos com aviso); `try/catch` em `save*` com aviso ao usuário; `ErrorBoundary` na raiz com ação "Restaurar dados locais" que limpa as chaves do `audioswitch.*`.

**Aceite.** Testes com `projects = {}`, `draft = "x"`, JSON truncado e cota excedida: o app abre, mostra aviso e preserva os dados válidos restantes.

## ST-12 — Opções exibidas que o motor ignora (E36, P1)

**Evidência.**

| Opção na UI | Onde aparece | Situação no motor |
|---|---|---|
| Legenda externa | `new-job.tsx:183` | Lida em `config.cpp:58`, nunca usada por `job.cpp`; o preview só usa `request.subtitle` ou um `.srt/.ass/.ssa` com o mesmo nome do vídeo (`mux.cpp:1075-1089`). |
| `lowMemory` | `new-job.tsx:307` | Só lida/serializada (`config.cpp:99,156`). |
| `maxWorkers` | `new-job.tsx:309` | Só lida/serializada (`config.cpp:100,157`). |
| `qcDir` | `new-job.tsx:299` | Só lida/serializada (`config.cpp:71,128`); o painel QC é texto fixo "sem imagem" (`diagnostics.tsx:453-456`). |
| Aspecto uniforme ref/estrangeiro | `new-job.tsx:277-278` | Só lido/serializado (`config.cpp:81-82`). |
| Retenção e pasta de cache | `settings.tsx:31-38` | Nenhum código lê `retentionDays` ou `cachePath`; o cache é sempre `.avsync_cache` ao lado da saída (`cache.cpp:156-159`). |

**Justificativa.** O usuário acredita ter configurado algo que não acontece; no caso da legenda externa, o resultado final não contém a legenda escolhida.

**Solução.** Para cada linha: implementar com teste ou remover da UI e do esquema exportado. A legenda externa é a mais relevante: remapear com as âncoras (como `extract_subtitles` faz) e adicioná-la ao mux.

**Aceite.** Um teste por opção mostra efeito observável (arquivo, métrica ou comportamento); opções removidas não aparecem na UI e projetos antigos que as contenham abrem sem erro.

---

## Removido desta auditoria

- **Renumerados:** antigo ST-01 → ST-01 (causa corrigida: retomada fora do scheduler); ST-03 → ST-01, ST-06 e MTR-05; ST-08 → ST-09 (P1 → P3); ST-11 → ST-11; ST-12 → ST-10; ST-13 → ST-07.
- **Antigo ST-02 (P2):** rebaixado para P3 como ST-08, com justificativa.
- **Antigos ST-04, ST-05, ST-06 e ST-07:** duplicavam itens do motor; agora vivem em MTR-04, MTR-03, MTR-01 e MTR-07.
- **Antigos ST-09 e ST-10:** fundidos em ST-04; WAL continua sem justificativa medida.
- **Antigo ST-14 (README divergente):** obsoleto; `README.md:5` já concorda com a sequência de fases.
- **Antigo ST-15 (fronteiras de módulo):** sem achado concreto; a parte de observabilidade virou a entrega S16 do [plano](plano-melhorias.md).
