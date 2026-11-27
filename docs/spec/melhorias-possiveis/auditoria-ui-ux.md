# UI/UX, acessibilidade, responsividade e WebView2

## Escopo

Telas React em `apps/desktop/src` (`screens/*.tsx`, `state.tsx`, `widgets.tsx`, `main.tsx`, `style.css`) e a configuração Tauri que as hospeda (`src-tauri/tauri.conf.json`, `capabilities/default.json`). Leitura estática; nenhum teste com leitor de tela, em DPI alto ou no WebView2 foi executado nesta revisão.

Prioridades seguem a [legenda](achados.md#legenda). A revisão de diagnóstico (`diagnostics.tsx`) concentra os defeitos de maior impacto porque é a tela onde o usuário corrige âncoras antes do render.

---

## UX-01 — A revisão trata tempo do preview como tempo da referência (E29, P1)

**Evidência.** O preview é uma montagem de 6 clipes de 10 s (`preview_select.hpp:10-11`, `mux.cpp:1038-1299`). O core devolve o mapa de clipes (`mux_api.cpp:137-148`), mas `generate_preview` repassa só caminho e duração e `preview_ready_payload` não inclui clipes (`main.rs:447-449`). Na tela:

- `maxTime = duration || ...` (`diagnostics.tsx:52`) e `onLoadedMetadata` grava a duração do vídeo (`:375-377`). A linha do tempo de segmentos e âncoras, em segundos da referência (dezenas de minutos), passa a ser desenhada numa escala de cerca de 60 s; quase tudo fica fora da faixa.
- `seekTo` limita o tempo à duração do vídeo (`:197-201`): clicar numa âncora em 20:00 leva ao fim do preview.
- "Adicionar" cria `{ ref: playhead, foreign: ... ?? playhead }` (`:338-339`), com `playhead` vindo de `timeupdate` do preview (`:374`). Uma âncora em 0:35 do preview é gravada como 0:35 da referência, e não como o instante real daquele clipe.

**Justificativa.** O usuário corrige o mapa com base no que vê e ouve. Com a conversão errada, a âncora manual fica em outro ponto do episódio e o render resultante fica fora de sincronia, exatamente o que a revisão deveria impedir.

**Solução.** Propagar `clips: [{refStart, duration, previewStart}]` até a UI (também em `peek_preview`, gravando um JSON ao lado do MP4). Converter `preview → ref` em "Adicionar" e `ref → preview` em `seekTo`; quando o tempo pedido não estiver em nenhum clipe, mostrar aviso e oferecer gerar preview centrado nele. `maxTime` vem sempre da duração da referência (probe), nunca do vídeo.

**Aceite.**
- Teste unitário da conversão com o mapa padrão (6 × 10 s): os limites de cada clipe mapeiam ida e volta com erro ≤ 1 frame.
- E2E: pausar no segundo 35 do preview e adicionar âncora grava `ref` igual a `clips[3].refStart + 5` (± 1 frame).
- A linha do tempo mostra todos os segmentos com o preview carregado.

## UX-02 — Edição de âncoras é perdida ou interrompida (E30, P1)

**Evidência.**
- O `setInterval` de 1 s chama a `loadStatus` do primeiro render (`diagnostics.tsx:98-102`, deps `[jobId]`). Nela, `undo` é sempre `[]`, então `setAnchors(current => current.length && undo.length ? current : nextAnchors)` (`:94`) sempre troca o que o usuário editou pelo checkpoint persistido. Edições não recalculadas duram no máximo 1 s.
- A linha de âncora usa `key={`${item.ref}-${index}`}` (`:418`) e o `<input>` de tempo de referência altera `item.ref` a cada tecla (`:421-425`). A chave muda, o React desmonta a linha e o campo perde o foco depois de um caractere.
- Cada tecla chama `commitAnchors`, empilhando um passo de desfazer por caractere (`:203-206`); `Number("")` vira `0` quando o campo é apagado.

**Solução.** Estado local de "rascunho de âncoras" com flag `dirty`; o polling não toca nas âncoras enquanto `dirty` e mostra "há uma versão mais nova" se o checkpoint mudar. Chave estável por âncora (ID gerado ao carregar). Edição numérica com valor em texto e commit no `blur`/Enter, um passo de desfazer por commit, validação de número finito ≥ 0. Habilitar `eslint-plugin-react-hooks` (`exhaustive-deps`), que teria apontado a closure.

**Aceite.** E2E: editar uma âncora e esperar 5 s preserva o valor; digitar `123.45` no campo mantém o foco até o fim; desfazer volta o valor anterior em um passo; o lint passa sem desativar `exhaustive-deps`.

## UX-03 — Ações sem bloqueio de reentrada (E07, P1)

**Evidência.** "Iniciar" e "Revisar" (`new-job.tsx:326-327`) não usam o `busy` de `app.setBusy` como `disabled`; `engineAction` (`:137-158`) espera `startJob` e `refreshJobs`. Dois cliques rápidos criam dois jobs com a mesma configuração (e, no modo single, possivelmente o mesmo ID de milissegundo, ST-03). "Aprovar" (`diagnostics.tsx:335`) só desabilita quando o próximo `refreshJobs` mostra o job ativo; com a retomada síncrona (ST-01), isso pode levar o render inteiro.

**Solução.** Flag de operação em andamento por ação (ou por job), aplicada como `disabled` e `aria-busy`, liberada no `finally`. No core, a idempotência de ST-01 e ST-03 é a garantia real; o bloqueio de UI evita apenas o caso comum.

**Aceite.** Duplo clique (intervalo de 50 ms) em "Iniciar", "Revisar", "Aprovar", "Repetir" e "Retomar" gera uma chamada IPC cada (contador no `engine.ts` em modo de teste).

## UX-04 — Resultado de probe aplicado ao arquivo errado (E10, P2)

**Evidência.** `inspect` (`new-job.tsx:38-51`) aplica o resultado em `setProbeRef`/`setProbeForeign` sem verificar se `app.config.ref`/`foreign` ainda é o caminho sondado; os efeitos disparam a cada troca (`:101-106`). Trocar de arquivo enquanto o probe do anterior está em andamento (arquivos de rede ou grandes) mostra faixas do arquivo antigo para o novo; a seleção de faixa usa esses índices.

**Solução.** Token por chamada (contador ou `AbortController`) e descarte de resultados cujo caminho não seja mais o atual; o `busy` de probe fica por papel (ref/estrangeiro).

**Aceite.** Teste com `probeMedia` simulado com atraso de 2 s para A e 0,1 s para B: selecionar A e logo depois B deixa as faixas de B na tela.

## UX-05 — Progresso por etapa fixa (E23, P2)

**Evidência.** `stageProgress` (`types.ts:281-296`) converte status e etapa em percentuais fixos. O core só grava a etapa no início (`job.cpp`, `save_row`); extração de áudio, cenas, sincronização e mux podem ficar minutos no mesmo número. Callbacks de progresso existem no core (`extract_audio`, `scene.cpp:consume`, `uniform.cpp:183`) mas não chegam ao job; `sample_uniform` é chamado sem callback (`job.cpp:210`). A versão anterior propunha medir "400 ms do scheduler", o que mede o polling, não o progresso.

**Solução.** O job publica `{stage, stageProgress 0..1, etaSeconds?}` com limitação de frequência (por exemplo, a cada 1% ou 500 ms) via o evento de ST-06; a UI mostra percentual por etapa e global ponderado por pesos medidos em `benchmarks.md`.

**Aceite.** Em job de referência, nenhum intervalo maior que 5 s sem mudança visível de progresso durante etapas longas; o percentual global nunca regride.

## UX-06 — Não há como ouvir a sincronização proposta (E46, P2)

**Evidência.** `list_preview_tracks` lista faixas existentes da referência, do estrangeiro e da saída (`main.rs:357-397`); `generate_preview` remuxa o áudio escolhido sobre os clipes da referência sem aplicar o mapa de segmentos. Escolher a faixa estrangeira toca o áudio no tempo original do estrangeiro sobre o vídeo da referência, ou seja, sem sincronia; a faixa "saída" só existe depois do render.

**Justificativa.** A revisão pede para aprovar um mapa de sincronização sem permitir escutá-lo; o usuário aprova às cegas ou descobre o erro só no arquivo final.

**Solução.** Opção "estrangeiro sincronizado" no preview: aplicar `segments` (corte e atempo) apenas nas janelas dos 6 clipes, reaproveitando o código de `sync_audio` em intervalos curtos.

**Aceite.** Em par de teste com deslocamento conhecido, o preview sincronizado tem erro de alinhamento ≤ 40 ms medido por correlação cruzada com o áudio da referência em cada clipe; geração em menos de 2× o tempo do preview atual.

## UX-07 — Semântica e teclado na revisão (E12, P2)

**Evidência.**
- A linha do tempo tem `role="img"` (`diagnostics.tsx:393`) mas contém botões focáveis (`:395`); leitores de tela tratam `img` como folha e podem ignorar os filhos.
- Os marcadores têm 8 px de largura (`style.css:138-140`), abaixo do mínimo de 24×24 px da WCAG 2.2 (2.5.8).
- Três tabelas têm linhas com `tabIndex={0}` e `onClick` (`:403,419,443`); só a primeira reage a Enter, nenhuma a Espaço, e não há `role` nem nome acessível para a ação.
- `:focus-visible` cobre só `button`, `input` e `select` (`style.css:20-23`); linhas focáveis não mostram foco.
- O atalho global de Espaço (`:165-176`) chama `preventDefault` para qualquer alvo que não seja `input/textarea/select/video`, então Espaço não ativa nenhum botão da tela de diagnóstico.

**Solução.** Linha do tempo como `role="group"` com rótulo; marcadores com área de toque ≥ 24 px (pseudo-elemento) e rótulo "Âncora N, ref hh:mm:ss, estrangeiro hh:mm:ss". Trocar linhas clicáveis por um botão na primeira célula (ou grid com setas). Estilo de foco global (`:focus-visible` em `[tabindex]`). Atalho de Espaço só quando o foco estiver no player ou no `body`.

**Aceite.** axe-core sem violações críticas ou sérias na tela; navegação completa só por teclado (Tab, Enter, Espaço, setas) cobre: selecionar âncora, tocar e pausar, adicionar, editar, aprovar; foco sempre visível (verificação manual com roteiro em `benchmarks.md`).

## UX-08 — Diálogos sem gestão de foco (E11, P2)

**Evidência.** `AssignDialog` (`main.tsx:33-53`) e `ConfirmJobDelete` (`widgets.tsx:37-68`) declaram `role="dialog"` e `aria-modal`, mas não movem o foco para dentro ao abrir, não o prendem e não o devolvem ao gatilho. O primeiro não fecha com Escape; o segundo fecha por handlers de tela (`queue.tsx:70-73`, `history.tsx:45-48`), não pelo diálogo.

**Solução.** Usar `<dialog>` com `showModal()` (suportado no WebView2 Chromium), que entrega foco inicial, contenção e Escape; devolver o foco ao gatilho em `close`.

**Aceite.** Abrindo cada diálogo pelo teclado: o foco vai para a primeira ação; Tab não sai do diálogo; Escape fecha; o foco volta ao botão de origem.

## UX-09 — Menu kebab incompleto (E22, P2)

**Evidência.** `Kebab` (`widgets.tsx:6-35`) declara `role="menu"` e `aria-haspopup`, mas não move o foco para o primeiro item, não trata setas/Home/End e não devolve o foco ao botão ao fechar. Escape e clique fora estão nas telas (`queue.tsx:68-91`, `history.tsx:43-61`), não no componente.

**Solução.** Implementar o padrão "menu button" da WAI-ARIA APG no componente (foco, setas, Escape, Tab fecha) ou remover `role="menu"` e usar lista de botões simples, o que já é acessível.

**Aceite.** Teste com Testing Library: abrir com Enter foca o primeiro item; setas circulam; Escape fecha e devolve o foco ao botão.

## UX-10 — Janela pequena, tabelas e DPI (E21, P2)

**Evidência.** A janela não define `minWidth`/`minHeight` (`tauri.conf.json:13`). Tabelas têm `width: 100%` sem contêiner com rolagem (`style.css:93-94`); a tabela de âncoras tem dois `<input>` com `width: 100%` por linha (`style.css:24-31`). Abaixo de 800 px a barra lateral vira bloco no topo (`style.css:195-200`), mas as tabelas continuam em largura total. Escalas de 125–200% não foram testadas. Absorve o antigo E13.

**Solução.** `minWidth: 960, minHeight: 640` na janela; tabelas largas dentro de `.table-wrap { overflow-x: auto }`; colunas de caminho com `overflow-wrap: anywhere` (já existe `.path`, aplicar nas células); larguras mínimas nos inputs numéricos.

**Aceite.** Capturas em 960×640 com escala de 100%, 150% e 200%: nenhum corte de conteúdo nem rolagem horizontal da página inteira (só nas tabelas); textos de 200 caracteres sem quebrar o layout.

## UX-11 — Escolha de saída e sobrescrita no modo single (E47, P2)

**Evidência.** "Procurar" da saída chama `pickFile(VIDEO)` (`new-job.tsx:54-57`), que abre um diálogo de abrir arquivo e só aceita arquivos existentes; para um nome novo, o usuário precisa digitar o caminho. O toggle "sobrescrever" só aparece no lote (`new-job.tsx:210,259`); no single, saída existente vira `skipped` (`job.cpp:273-280`) sem oferta de sobrescrever.

**Solução.** Usar o diálogo de salvar (`save()` de `@tauri-apps/plugin-dialog`) para a saída; mostrar "sobrescrever" também no single, avisando quando o arquivo existe (`path_stat`).

**Aceite.** Escolher um nome novo pelo diálogo funciona; com saída existente e "sobrescrever" desligado, a revisão de configuração avisa antes de enfileirar.

## UX-12 — Textos crus, ações redundantes e itens inalcançáveis (E42, P3)

**Evidência.**
- Resultado do histórico é o status cru (`history.tsx:82`); a coluna de tipo mostra "segment" fixo (`diagnostics.tsx:405`); origem da âncora (`:420`) e etapa (`:318,322`) não são traduzidas.
- `finishedAt` é sempre vazio porque `fromNative` grava `createdAt: ""` (`state.tsx:75,91`) e `row_json` não expõe `created_at/updated_at` (`store.cpp:285-292`).
- Dois botões de cancelar na mesma tela (`diagnostics.tsx:324-327` e `:332-334`).
- Na fila, os itens "Retomar" (para `failed/cancelled/interrupted`) e "Repetir" (`queue.tsx:128-130`) nunca habilitam para esses status, porque `queue.tsx:93` manda esses jobs para o histórico.
- O histórico oferece "Repetir" para `completed` e `skipped` (`history.tsx:87`).

**Solução.** Traduzir status, etapa e origem pelo `i18n`; expor datas no `row_json`; um único botão de cancelar; habilitar ações pela tabela de transições de ST-07.

**Aceite.** Nenhuma string interna (`analyzing`, `segment`, `visual`) visível com o idioma em pt; histórico mostra data de término; nenhum item de menu permanentemente desabilitado.

## UX-13 — Re-renderização da árvore inteira (E48, P2, hipótese)

**Evidência.** `refreshJobs` substitui `queue` e `history` a cada 1 s (`state.tsx:124-135,142`), mesmo sem mudança; o contexto `useApp` entrega um objeto novo e todas as telas re-renderizam. Na revisão, `onTimeUpdate` (`diagnostics.tsx:374`) atualiza `playhead` cerca de 4×/s durante a reprodução, re-renderizando as três tabelas, inclusive dois `<input>` por âncora.

**Justificativa.** Com centenas de âncoras ou jobs, isso pode gerar tarefas longas e travar a digitação. Não foi medido; fica como hipótese até o profiling.

**Solução.** Só atualizar o estado quando a lista mudar (comparação por `id+status+stage+progress`); separar contextos (fila, preferências, revisão); isolar o playhead num componente próprio (ou `ref` + `requestAnimationFrame`); memorizar as tabelas.

**Aceite.** Com 500 jobs e 300 âncoras, React Profiler mostra 0 renders da tela de diagnóstico por segundo sem mudança de dados; durante a reprodução, só o componente do playhead re-renderiza; nenhuma tarefa longa > 50 ms no traço do WebView2.

## UX-14 — Player e preview não validados no WebView2 (E19, P1, lacuna)

**Evidência.** `15-sequencia-de-implementacao.md:144` registra que o player com proxy não foi exercitado dentro do WebView2. O preview é servido por `asset:` (`tauri.conf.json:15-16`); `copy_video_clip` estende cada clipe em 0,2 s (`mux.cpp:1003`), o que pode sobrepor clipes e gerar DTS não monotônico na montagem, algo que só se verifica com ffprobe no arquivo gerado (hipótese).

**Checklist de aceite (executar no app empacotado, Windows limpo, WebView2 Evergreen e Fixed):**
1. Preview H.264/AAC e HEVC (se o sistema tiver a extensão) carregam e tocam; erro de codec mostra mensagem acionável (`mux.cpp:1062-1066`).
2. Busca por âncora leva ao frame correto dentro do clipe (depende de UX-01).
3. `ffprobe -show_packets` da montagem: DTS estritamente crescentes e sem lacunas > 1 frame entre clipes.
4. Troca de faixa de áudio durante a reprodução preserva a posição (`diagnostics.tsx:229,259-267`).
5. Caminho com acentos, espaços e > 260 caracteres carrega pelo `asset:` (ligado a MTR-07).
6. Arrastar e soltar arquivos usa `onDragDropEvent` (`main.tsx:90-95`), não o `File.path` do navegador.

## UX-15 — Superfície do protocolo `asset:` e comandos de arquivo (E44, P2)

**Evidência.** `assetProtocol.scope: ["**"]` (`tauri.conf.json:16`) permite à página carregar qualquer arquivo do disco por URL; `read_text_file` e `write_text_file` (`main.rs:126-134`) leem e gravam qualquer caminho sem validação. A CSP restringe origem de scripts a `'self'` (`tauri.conf.json:15`), então explorar isso exige injeção de conteúdo; o risco é de defesa em profundidade.

**Solução.** Restringir o escopo do `asset:` ao diretório de previews (`$APPDATA/previews/**`) e acrescentar dinamicamente (`asset_protocol_scope().allow_file`) os arquivos escolhidos pelo usuário. Validar extensões e diretórios permitidos em `read_text_file`/`write_text_file` ou usar o plugin `fs` com escopo.

**Aceite.** Requisição `asset:` para `C:\Windows\win.ini` é negada; previews e arquivos escolhidos continuam carregando; `write_text_file` fora dos diretórios permitidos devolve erro.

---

## Removido desta auditoria

- **Contraste insuficiente:** removido. Razões calculadas sobre o fundo dos painéis (`#1b1821`): texto `#f5f1fa` 15,8:1; texto secundário `#c4b8cd` 9,3:1; botão primário (texto sobre `#752cc1`) 6,5:1; perigo (texto sobre `#8a3148`) 7,2:1; contorno de foco `#cbabff` 9:1. Todos passam AA.
- **Excesso de anúncios `aria-live`:** removido. A região global (`main.tsx:120-122`) só muda quando há aviso; o painel de progresso (`diagnostics.tsx:320`) é `polite` e o texto muda por etapa, não a cada segundo.
- **Renumerados:** antigo UX-01 → UX-03; UX-02 → UX-04; UX-03 (polling) → ST-06 e UX-13; UX-04 → UX-08 (ampliado ao diálogo de exclusão); UX-05 → UX-07; UX-06 → UX-10; UX-07 → UX-09; UX-08 → UX-05; UX-10 → UX-10 (DPI) e UX-07 (foco), com o contraste removido. UX-01, UX-02, UX-06, UX-11, UX-14 e UX-15 são novos ou vieram de E19.
- **Antigo UX-09 (rótulos):** corrigido e incorporado em UX-12 com a evidência de datas.
- **Partes de backend dos itens de UI** (unicidade de ID, retomada síncrona): movidas para ST-01 e ST-03; aqui fica só o comportamento visível.
