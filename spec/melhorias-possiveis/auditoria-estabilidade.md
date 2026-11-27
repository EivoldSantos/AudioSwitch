# Estabilidade, arquitetura e manutenibilidade

## 1. Ciclo de vida e concorrência

### ST-01 — Falha no resume deixa job preso no conjunto running (P1)

`main.rs::resume_job` insere o ID no conjunto `running` antes de `spawn_blocking`; `?` em erro de join ou retorno de `job_resume` sai sem remover o ID. A UI da fila dispara `resumeJob` em `void run(...)` sem catch local na chamada apontada. O job pode parecer ocupado e não voltar ao scheduler.

**Aceite:** guarda RAII/finally para retirar ID em sucesso e erro; erro é mostrado com mensagem recuperável; falha simulada seguida de retry conclui sem reiniciar a aplicação.

### ST-02 — Mutex poisoned com unwrap em worker (P2)

O scheduler usa `lock().unwrap()` em conjuntos/configuração e ao remover job. Panic em thread pode envenenar mutex; chamada posterior pode gerar novo panic. Avaliar recuperação/controlar erro em comandos assíncronos.

**Aceite:** falha isolada não derruba worker/UI; estado inconsistente é reportado e recuperável; nenhum `unwrap` em lock que possa ser alcançado por erro de processamento sem justificativa documentada.

### ST-03 — `spawn_blocking` e threads sem cancelamento/limite comum (P1)

Jobs têm limite do scheduler, mas preview usa `spawn_blocking`; dependências C++/FFmpeg/OpenCV também podem abrir threads internas. Shutdown e cancellation da aplicação não provam que os trabalhos nativos parem.

**Aceite:** ownership claro para worker, token de cancelamento difundido e shutdown bounded; total de trabalho e threads limitado/documentado; fechar aplicação durante operação deixa arquivos e estado consistentes.

## 2. Integridade de entrada, saída e temporários

### ST-04 — Erros de demux/read propagados (P1)

Tratar EOF e erro como estado distinto em loops FFmpeg. Não concluir trailer/publicação quando houve leitura truncada. Cobrir em áudio, vídeo e preview.

### ST-05 — Política de overwrite atômica (P1)

Resolver o defeito E04. Revalidar destino no commit sem janela TOCTOU; sem substituir output/outro arquivo com overwrite desativado. Com overwrite ativado, estratégia deve manter backup/rollback ou atomic replace conforme filesystem.

### ST-06 — Temporários e recuperação pós-crash (P1)

Manifestar temporários pelo job, manter diretório/staging names com ownership, remover em RAII na saída normal e reconciliar órfãos no startup sem seguir symlink ou apagar dados do usuário. A auditoria atual não prova comportamento crash-safe.

**Aceite:** sucesso/falha/cancel/crash-injetado removem 100% dos temporários próprios; outputs finais intactos; relatório lista leftovers e nunca faz sweep indiscriminado.

### ST-07 — Paths, Unicode e permissões (P2)

Testar caminho UTF-8/UTF-16, UNC, caracteres fora de BMP, caminho longo, read-only, arquivo em uso e ACL negada. Criação de diretório e conversões devem propagar erro original, não retornar caminho vazio ou aceitar preparação incompleta.

## 3. ABI, alocação e persistência

### ST-08 — Fronteira Rust/C++ C ABI (P1)

Auditar cada export: entrada nula/tamanho inválido/JSON inválido/path impossível; captura de exceção C++; propriedade de string e função de liberação; cota e resultado de erro versionados. Não há nesta auditoria prova de que uma exceção cruza ABI; é uma lacuna de cobertura crítica.

**Aceite:** exceção não atravessa C ABI; fuzz/adversarial input não causa crash/UB; cada buffer é liberado uma vez; erros possuem código estável e mensagem segura.

### ST-09 — Estado inválido depois de falha no SQLite (P1)

Em `store.cpp::open`, o caminho da base é guardado antes de a criação do schema ser confirmada. Se o `CREATE TABLE` falhar, conexão e path globais podem permanecer definidos; a chamada seguinte para o mesmo path toma o atalho `g_db && g_path == path` e pode retornar sucesso sem validar schema. `job.cpp::run_batch` ignora o resultado de `store::open`; `save_row` também descarta falhas de `upsert`. Isso pode fazer o processamento continuar sem persistir estados necessários para recuperação.

**Aceite:** falha de schema simulada nunca deixa `open` reportar sucesso em nova chamada; batch aborta com erro se store não abre; erro de upsert altera o estado do job para failed e aparece no diagnóstico. Reabrir após corrigir permissão/schema recupera de forma explícita.

### ST-10 — SQLite e statements (P2)

Conexão global e mutex serializam ações. `sqlite3_finalize` é manual; validar todos `prepare/bind/step/exec/close` e tratar busy, disk-full, permission, corrupt. RAII reduz leaks em early return. WAL só após evidência de contenção e teste de recuperação.

**Aceite:** stress com 100 jobs, falhas injetadas, banco bloqueado/disco cheio; sem statement/conexão aberta após shutdown; consistência de estados e recovery em reopen.

### ST-11 — Estado persistido e migrações (P2)

Preferências, draft, projects e queue usam localStorage na UI; job/history persistem pelo engine. Definir schema versionado, validação de dados e política de retenção. Evitar duplicar autoridade de status em UI/native store.

**Aceite:** JSON legado/inválido recupera sem tela branca; migração preserva projeto válido; limite de histórico não apaga outputs; autoridade da fila claramente definida.

## 4. Lote e ciclo operacional

### ST-12 — Lote 100 e restart (P1)

`run_batch` processa os pares sequencialmente; a UI queue/scheduler tem outro modelo. Exercitar o caminho batch e a fila nativa separadamente, com casos válidos e falhas. Reiniciar no meio e confirmar transições `interrupted`/resume, IDs não presos, logs limitados e DB consistente.

**Aceite:** 100/100 resultados esperados; falha de um item não aborta itens independentes; UI responde; sem crescimento de handles ou memória contínuo; nenhum temporário sobrado.

### ST-13 — Estados e idempotência de comando (P1)

Documentar máquina de estados e legalidade de pause/resume/cancel/retry; proteger double-submit; garantir terminal states imutáveis salvo retry explícito; reconciliar evento versus polling.

**Aceite:** transições inválidas recusadas com erro de domínio; repetição de comando é idempotente ou reportada; teste de concorrência não produz duplicatas nem regressão de estado.

## 5. Manutenibilidade e documentação

### ST-14 — README e status de fase divergentes (P2)

README descreve estágio inicial, enquanto sequenciamento/spec e transcript declaram fases 0–6 completas. Resolver fonte de verdade, declarar plataforma/limitações e status da fase 7 pendente. Não usar a geração do instalador como comprovação de instalação limpa.

**Aceite:** README, roadmap, spec e pipeline concordam sobre funções existentes, dependências empacotadas, limitações e etapas ainda não verificadas.

### ST-15 — Fronteiras de módulo e observabilidade (P2)

Separar orchestration/scheduler, serviço de preview, pipeline e persistência por APIs tipadas sem introduzir abstração antes de gargalo. Perfil por etapa inclui versão/hash/config sanitizada. Erro precisa ter contexto e ação sugerida.

**Aceite:** falha reportável sem log sensível; perfil tem baixo overhead; ownership/lifetime documentados; API interna não depende de strings JSON sem schema validado.
