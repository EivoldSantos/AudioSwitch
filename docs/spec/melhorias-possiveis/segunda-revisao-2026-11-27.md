# Segunda revisão do AudioSwitch

**Base:** árvore de trabalho de 27/11/2026 sobre o commit `9d9424a`, com as alterações locais ainda não commitadas que implementam parte do [plano](plano-melhorias.md): manifesto do preview, `io_utf8`, `job_state.hpp`, `ErrorBoundary` e `preview-map.ts`.
**Escopo:** preview (Rust e core) e persistência da UI. Leitura estática; nenhum cenário foi reproduzido em runtime.

Os cinco apontamentos originais foram conferidos no código e se confirmam. Dois tiveram a prioridade ajustada, e três achados novos foram acrescentados (R6 a R8).

| ID | Prioridade | Assunto | Veredito |
|---|---|---|---|
| R1 | P2 (era P1) | Reserva de preview presa e limpeza fora da reserva | confirmado; gatilho raro |
| R2 | P1 | Cache de preview ignora âncoras, legenda e faixa de fala | confirmado |
| R3 | P2 | Manifesto inválido servido como pronto | confirmado; agravado: reabre o E29 |
| R4 | P2 | Progresso de outra faixa | confirmado; bloqueia os controles |
| R5 | P3 (era P2) | Falha de `localStorage` na carga do módulo | confirmado; gatilho improvável no WebView2 |
| R6 | P1 | Correção de caminhos UTF-8 incompleta (MTR-07) | novo |
| R7 | P3 | `#[tauri::command]` em função auxiliar e código morto | novo |
| R8 | P3 | Pedido duplicado de preview responde como sucesso vazio | novo |

---

## R1 — Reserva de preview presa e limpeza fora da reserva (P2)

**Evidência.**
- `generate_preview` (`main.rs:605-692`) insere a chave em `previews` (`:626`) e chama `job_status(app.clone(), id.clone())?` (`:628`). Se a chamada devolver `Err` (falha da ponte em `call_json`), o `?` sai sem passar pelas remoções de `:630`, `:639` e `:672`.
- Daí em diante, todo pedido para a mesma faixa cai em `busy.contains(&key)` (`:618-619`) e recebe "1% extract" até reiniciar o app.
- A chave é liberada em `:672`, antes de apagar `.progress` e a saída (`:678-679`, `:687-688`). Um novo pedido que entre nesse intervalo grava o próprio `.progress` (`:654`), e o pedido anterior o apaga; a UI passa a mostrar a faixa como ociosa durante a geração.

**Prioridade.** `job_status` só devolve `Err` em falha da ponte (NUL na requisição ou JSON inválido do core); os erros de domínio chegam como `ok:false` e são tratados em `:629-631`. O gatilho é raro. Por isso, P2 e não P1. A correção é pequena.

**Solução.** Guarda RAII (struct com `Drop`) criada logo após o `insert`, que remove a chave só depois da limpeza dos arquivos de falha. Todos os retornos antecipados passam a ser cobertos pela guarda.

**Aceite.**
- Teste com `job_status` substituído por um que devolve `Err`: um segundo pedido na mesma sessão inicia a geração e produz preview válido.
- Teste com falha do core seguida de novo pedido imediato: o `.progress` do segundo pedido continua existindo até a conclusão.

## R2 — Cache de preview ignora os insumos (P1)

**Evidência.**
- `preview_output_path` (`main.rs:551-560`) monta o nome só com job, faixa e o sufixo fixo `-c60`.
- `generate_preview` devolve o cache (`:621-625`) antes de ler âncoras (`:644-648`), legenda (`:649`) e faixa de fala (`:650-651`).
- Esses valores mudam o resultado: âncoras e `mapAudio` remapeiam o áudio estrangeiro (`:665-668`); legenda e faixa de fala decidem quais clipes são escolhidos.
- `recalculate_review` (`main.rs:408-446`) grava as âncoras novas e não invalida previews; a única remoção de previews é em `delete_job` (`:366`).

**Justificativa.** Depois de corrigir âncoras e recalcular, o usuário continua ouvindo a sincronização antiga e aprova com base nela, que é exatamente o que o preview sincronizado (UX-06) deveria evitar. O mesmo acontece quando o preview foi gerado antes da análise terminar, com a faixa de fala ainda em `0..0`.

**Solução.** Calcular uma impressão digital dos insumos efetivos (faixa, `streamIndex`, âncoras normalizadas quando `mapAudio`, legenda com tamanho e data, `speechStart`, `speechEnd`, `dbThreshold` e uma versão do algoritmo) e usá-la no nome do arquivo ou no manifesto. Para isso, ler o `job_status` antes de testar o cache. Remover as versões anteriores da mesma faixa ao publicar.

**Aceite.**
- Alterar uma âncora de faixa estrangeira e recalcular: o próximo preview é regenerado e o deslocamento medido entre os áudios muda conforme a âncora.
- Repetir sem mudança: resposta `cached: true` sem chamar o core.
- Após 10 recálculos, a pasta `preview` contém uma única versão por faixa.

## R3 — Manifesto inválido servido como pronto (P2)

**Evidência.**
- `preview_is_ready` (`main.rs:491-497`) só testa se o MP4 tem mais de 1 KiB e se o `.json` existe.
- `preview_sidecar` (`:596-602`) converte erro de leitura ou de parse em `{}`; `peek_preview` e o cache devolvem então `clips: []` (`:569`, `:623`).
- No core, o manifesto é gravado direto no caminho final com `std::ofstream` (`mux.cpp:1353-1362`), sem conferir o resultado de `<<` nem o fechamento, e antes de publicar o MP4 (`:1363-1367`). Uma gravação truncada (disco cheio, processo encerrado) ou um MP4 antigo publicado ao lado de um manifesto novo ficam marcados como prontos.

**Agravante.** Com `clips` vazio, `previewToRef` e `refToPreview` devolvem o tempo sem conversão (`preview-map.ts:4,16`). A tela volta ao defeito E29 (UX-01): âncora manual gravada com o tempo do preview e busca limitada à duração da montagem. No caminho de `onGenerate`, `setClips` só roda quando a lista vem preenchida (`diagnostics.tsx:254`). Um manifesto vazio mantém os clipes do preview anterior, possivelmente de outra faixa ou versão, e a conversão usa um mapa errado sem nenhum aviso.

**Solução.** Gravar o manifesto em `*.json.as-tmp`, conferir a gravação e publicá-lo com `MoveFileExW` depois do MP4, para que a existência do manifesto marque o fim da publicação. Em `preview_is_ready`, exigir manifesto que faça parse, com `schemaVersion` conhecido e `clips` não vazio, de duração positiva e soma igual à `duration`. Manifesto inválido apaga o par e força nova geração.

**Aceite.**
- Manifesto truncado em qualquer byte: `peek_preview` nunca devolve `ready: true`.
- Depois da regeneração, buscar uma âncora leva ao instante convertido pelos clipes (teste de `preview-map` com o manifesto lido do disco).
- Encerrar o core entre a publicação do MP4 e a do manifesto deixa um estado não pronto.

## R4 — Progresso de outra faixa (P2)

**Evidência.**
- `peek_preview` (`main.rs:563-576`) usa `read_progress_file(&progress)` e, se não houver arquivo, `find_job_progress(&dir, &id)` (`:572`). Essa função percorre a pasta e devolve o primeiro `{id}-*.progress` (`:528-541`).
- Na UI, um progresso maior que zero liga `previewBusy` (`diagnostics.tsx`, efeito de preview). Isso desabilita "Gerar" e o seletor de faixa.

**Justificativa.** Enquanto a faixa A é gerada, escolher a faixa B mostra o progresso de A como se fosse de B e bloqueia os controles; quando A termina, B continua sem preview. A varredura também é feita a cada 400 ms de polling.

**Solução.** Consultar só o `.progress` da chave exata; remover `find_job_progress`. Se for preciso mostrar "outra faixa em geração", devolver isso num campo separado, sem ligar `previewBusy`.

**Aceite.** Gerar A e consultar B no mesmo job: B fica ociosa, com "Gerar" habilitado, e a consulta não enumera o diretório (verificável removendo a permissão de listagem da pasta em teste).

## R5 — Falha de `localStorage` na carga do módulo (P3)

**Evidência.**
- `migrate()` roda ao carregar `storage.ts` (`:46`) e chama `localStorage.getItem(keys.schema)` fora de `try` (`:33`).
- Uma exceção nesse ponto interrompe a avaliação do módulo e de todos que o importam, inclusive `state.tsx` e `error-boundary.tsx`. O `ErrorBoundary` (`main.tsx:142`) não captura erros de importação, e a janela fica vazia.
- `loadLocale` e `loadMode` (`storage.ts:48-63`) leem sem proteção e servem de inicializadores de `useState` (`state.tsx:101-102`). Nesse caso o `ErrorBoundary` captura, mas a ação dele chama `resetBrokenStorage` (`error-boundary.tsx:26`), que apaga as chaves e contraria a preservação dos dados.

**Prioridade.** No WebView2 do Tauri, com perfil próprio, `getItem` só lança com o armazenamento bloqueado por política. O efeito é grave, mas o gatilho é improvável: P3, com correção barata.

**Solução.** Levar `migrate` para dentro de `try` e chamá-la de forma preguiçosa, na primeira leitura. Usar um adaptador que, na primeira exceção, passa a operar num `Map` em memória durante a sessão e avisa o usuário. `loadLocale` e `loadMode` passam a usar `read`. Ao detectar falha de acesso, o `ErrorBoundary` não deve apagar dados.

**Aceite.** Teste com `getItem` e `setItem` lançando `SecurityError` antes da importação: a tela de idioma aparece, a escolha vale para a sessão e nenhuma chave existente é removida.

## R6 — Correção de caminhos UTF-8 incompleta (P1, novo)

**Evidência.** `io_utf8.hpp` (`open_utf8`, `write_file`, `read_file`) é usado em `job.cpp`, `store.cpp`, `cache.cpp` e `wav.cpp`. Ainda abrem arquivos com fluxos estreitos sobre texto UTF-8:

| Local | Arquivo | Efeito com acento no caminho |
|---|---|---|
| `mux.cpp:180` | `.progress` do preview | progresso não aparece |
| `mux.cpp:1354` | manifesto do preview | preview falha com "Cannot write preview sidecar" |
| `subtitles.cpp:165` (`read_text_file`) | legenda externa (`job.cpp:587`), cues do preview (`mux.cpp:938`), `tracks_api.cpp:66` | legenda escolhida não é lida |
| `subtitles.cpp:179` (`write_text_file`) | legendas remapeadas (`job.cpp:601`, `audio.cpp:750,759`), `tracks_api.cpp:77` | job falha ao gravar legenda |
| `audio.cpp:596,716,724` | `fs::path` construído de `std::string` e `.sup` com `ofstream` | diretório e `.sup` com nome errado |

**Justificativa.** O preview fica em `%APPDATA%`, dentro do perfil do usuário. Num perfil com acento (comum em pt-BR), todo preview falha. A legenda externa, entrega nova do plano, falha para pastas acentuadas.

**Solução.** Trocar esses pontos por `io::read_file`/`io::write_file` e construir `fs::path` a partir de `io::wide(...)`. Acrescentar ao CI a checagem por busca textual que proíbe `std::ifstream`/`std::ofstream` e `fs::path(std::string)` em `core/src`, prevista em MTR-07.

**Aceite.** O teste de integração de MTR-07 (saída em `C:\tmp\vídeos ñandú\`, `%APPDATA%` simulado com acento e legenda externa no mesmo diretório) conclui job e preview; a checagem de CI encontra zero ocorrências.

## R7 — Atributo de comando em função auxiliar e código morto (P3, novo)

**Evidência.** `preview_sidecar` (`main.rs:595-596`) tem `#[tauri::command]`, mas é uma função auxiliar que recebe `&Path` e não está registrada em `generate_handler!` (`:711-733`). `find_job_preview` está marcada com `#[allow(dead_code)]` (`:514`).

**Solução.** Remover o atributo e a função morta.

**Aceite.** `cargo clippy -- -D warnings` sem `allow(dead_code)` no arquivo.

## R8 — Pedido duplicado de preview responde como sucesso vazio (P3, novo)

**Evidência.** Quando a chave já está reservada, `generate_preview` devolve `ok: true, ready: false` sem `output` (`main.rs:618-619`). Em `onGenerate`, essa resposta segue para `peek_preview` e, sem saída pronta, para `report`, que não mostra erro para `ok: true`. O botão volta ao estado normal sem preview e sem aviso, mesmo com a geração anterior ainda em curso.

**Solução.** Responder `ok: false` com código `preview_busy`, ou fazer a UI tratar `ready: false` retomando o polling de progresso da mesma chave.

**Aceite.** Dois cliques em "Gerar" para a mesma faixa: um único processamento no core, e a UI mostra o progresso até o preview carregar.

---

## Relação com a primeira revisão

- R1, R3, R4 e R8 refinam MTR-10 (entrega S13): o preview já é atômico para o MP4, mas a reserva, o manifesto e o progresso ainda não seguem o critério.
- R2 é condição para o aceite de UX-06 (S24).
- R3 reabre o E29 (UX-01, S14) quando o manifesto falha.
- R5 complementa ST-11 (S25).
- R6 mantém o MTR-07 (S11) aberto.
- R7 é limpeza.

Nenhum destes itens altera a ordem das fases do plano.
