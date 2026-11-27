# Auditoria do motor de processamento

## Escopo e certeza

Revisão estática de `core/src` e da ponte Tauri em `apps/desktop/src-tauri/src/main.rs`. Não foram executados benchmarks, testes ou compilação nesta etapa. Os fluxos citados são evidência de código; custos relativos, picos e latências permanecem por medir.

## Pipeline funcional a medir

O percurso envolve probe e validação, extração de frames para matching, matching/âncoras e segmentos, decode/sincronização de áudio, geração de WAV/temporários, mux com validação, commit/publicação e atualização do estado persistido. Preview é um fluxo separado que também consome decode/encode/mux. O protocolo deve registrar tempo e recursos de cada fase, não apenas o wall time total.

## Achados

### MTR-01 — Cancelamento não percorre as operações longas (P1)

`job.cpp` consulta comandos entre estágios. Porém, ao entrar no processamento de áudio/mux, não há propagação comprovada do token/callback para todos os loops internos. O decode de áudio chama o callback de progresso sem usar seu retorno para abortar. Um cancel pode, portanto, esperar até a operação nativa concluir.

**Risco:** operação longa continua usando CPU/disco após o usuário cancelar; UI pode sugerir estado cancelado antes de o worker parar se as transições divergirem.

**Aceite:** cancelar em decode, sincronização, encode e mux; p95 pedido→worker parado abaixo de 2 s por fase em corpus fixado; sem output final parcial; staging e temporários removidos; output pré-existente permanece com hash igual.

### MTR-02 — PCM e cópias escalam com duração/canais (P1)

`audio.cpp` acumula PCM completo; `wav.cpp::write_wav` cria outra representação ao escrever; `read_wav` carrega bytes e depois preenche samples; sincronização copia `concatenated` para `final_pcm`. O pico potencial cresce com duração, taxa, canais e concorrência. Como referência de ordem de grandeza, PCM s16 estéreo 48 kHz ocupa ~0,69 GB por hora por buffer completo.

`lowMemory` é carregado/serializado em configuração, mas não controla visivelmente as rotinas centrais.

**Aceite proposto:** tornar processamento em blocos e buffers reutilizáveis; verificar saída sample/segment parity; em fixture de 2 h, s16 estéreo 48 kHz, medir private bytes; meta inicial de pico <=1,25× um buffer PCM equivalente, sem wall time >5% pior que baseline. Definir efeito verificável para `lowMemory`, ou remover a opção antes de anunciar suporte.

### MTR-03 — Erro de leitura pode se passar por EOF (P1)

Loops de `av_read_frame` em áudio/mux encerram em retorno negativo, sem distinguir explicitamente `AVERROR_EOF` dos demais erros. Alguns fluxos seguem com flush/trailer e podem produzir artefato estruturalmente fechado, porém truncado.

**Aceite:** EOF é o único retorno negativo considerado conclusão normal; erro de leitura cancela a fase e impede publicação; injeção de erro comprova estado failed e output preexistente preservado.

### MTR-04 — Destino overwrite é forçado no mux (P1, bloqueante de integridade)

`job.cpp` faz uma validação inicial da existência do destino, mas atribui `config.overwrite || true` à configuração do mux. Isso sempre ativa sobrescrita; se outro processo criar o destino depois da validação, commit pode substituir esse arquivo mesmo com overwrite desativado.

**Aceite:** propagar opção sem coerção; revalidar no commit de forma sem race; teste cria destino após início e compara SHA-256: com overwrite=false, hash original não muda e job relata conflito.

### MTR-05 — Preview fora do orçamento de concorrência (P1)

`generate_preview` chama `spawn_blocking` para o core e não registra esse trabalho no set de jobs que o scheduler limita. Vários previews e jobs podem coexistir. O ganho/perda de throughput não é conhecido; há risco de picos de memória, thread oversubscription e saturação de disco.

**Aceite:** scheduler/semáforo comum ou orçamento explícito para preview; chamadas iguais são deduplicadas; preview obsoleto pode ser cancelado; concorrência combinada é medida e UI permanece p95 <100 ms.

### MTR-06 — Frames mantidos e threads automáticas (P1, hipótese de gargalo)

Extração de cena mantém coleções de frames em memória; matching usa `cv::matchTemplate`. Decoders configurados com thread count automático podem somar suas threads às do OpenCV e à concorrência por job. É plausível que matching/decode seja gargalo em 4K ou lote, mas não existe perfil que prove isso.

**Aceite:** perfilar decode/extract/matching separadamente, registrar threads totais, RAM, wall/CPU e I/O em concorrência 1/2/4; escolher orçamento global que não ultrapasse RAM definida e preserve os resultados goldens. Cache LRU ou streaming só após medir redução de pico e custo de recomputação/I/O.

### MTR-07 — SQLite global serializa operações (P2)

`store.cpp` mantém conexão global protegida por mutex e finaliza statements manualmente. Além disso, se o `CREATE TABLE` falhar, o estado global do handle/path pode levar uma segunda abertura do mesmo caminho a retornar sucesso sem schema válido. `run_batch` ignora retorno da abertura e `save_row` descarta erros de upsert; existe risco concreto de fila continuar sem persistir estados. Serialização pode ser adequada à baixa frequência; não remover lock nem ativar WAL sem medir contenção/durabilidade.

**Aceite:** RAII para statement/transaction, checagem de todos os códigos SQLite, teste de criação de schema falha e reabertura do mesmo path, propagação de erros de open/upsert para job, disco cheio/banco bloqueado/corrupção e stress concorrente. Mudança de journal mode condicionada a evidência de contenção.

### MTR-08 — I/O temporário e remux/copy não quantificados (P1)

Há WAV, frames, staging e artefatos de preview. Não há contabilidade publicada de bytes por fase ou comparação de leituras/escritas úteis contra redundantes.

**Aceite:** registrar bytes lidos/escritos e número/tamanho dos temporários por etapa; remover apenas cópia comprovadamente redundante; medir cold/warm cache; comparar inventário de streams, timestamps, tags, chapters, attachments e hashes quando stream copy for esperado.

### MTR-09 — Precisão de progresso e limites de concorrência (P1)

Worker da fila faz polling de 400 ms; isso só caracteriza o loop do scheduler, não o tempo entre progresso nativo, arquivo/evento, bridge e render. Limite de job não equivale a limite de threads FFmpeg/OpenCV nem de previews.

**Aceite:** timestamp nos marcos nativo→bridge→UI; p99 de atualização <=500 ms em carga; medir total de threads e topologia 1/2/4/N, além de concorrência recomendada. Não presumir que 400 ms cumpre meta ponta a ponta.

## Hipóteses de otimização que não são decisões

- PCM em blocos deve ser avaliado contra precisão e codecs que exigem lookahead.
- Cache de frames reduz decode repetido, mas pode ampliar RAM; orçamento LRU/spill exige medir ambos.
- Reduzir threads pode melhorar lote por evitar oversubscription e piorar job único em CPU grande.
- Reuso de dados entre etapas só vale quando formatos/configurações e lifetime são compatíveis.
- Manter prioridade para stream copy/remux quando permitido; não recodificar para perseguir MB/s.
