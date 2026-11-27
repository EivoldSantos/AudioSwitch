# Auditoria de UI/UX

## Estado e limites

O transcript informa que foram adicionados menu kebab para ações de fila, estado/cache de preview e progresso visual de preview/jobs. O código atual contém menus, progresso e polling. Isso demonstra a implementação de componentes, não valida ergonomia sob uso real, WebView2 ou acessibilidade completa.

## Achados por subitem

### UX-01 — Evitar envio repetido (P1)

`new-job.tsx::engineAction` marca estado busy, mas os botões de iniciar/analisar não derivam `disabled` desse estado. Clique repetido antes da resposta nativa pode enfileirar jobs duplicados.

**Aceite:** bloquear a ação enquanto pendente e proteger também a camada de comando contra duplicata/idempotência; duplo clique/Enter rápido gera um único ID e um único job.

### UX-02 — Resultados de probe precisam corresponder à seleção atual (P2)

`inspect(role,path)` atualiza o estado após await sem comparar o caminho selecionado/versão da requisição. Duas probes resolvidas fora de ordem podem mostrar trilha/metadados do arquivo anterior.

**Aceite:** selecionar arquivo A e depois B, forçar B terminar antes de A; somente B aparece. Mudança/limpeza do campo invalida resposta antiga; erro não deixa metadados incompatíveis.

### UX-03 — Polling e atualização concorrente (P2)

`refreshJobs` é acionado por timer de 1 s e eventos; `loadStatus` por timer, além de atualizações de preview. Sem serialização/token de geração, respostas lentas podem chegar fora de ordem e renderizar estado regressivo.

**Aceite:** chamadas serializadas/coalescidas ou resultados obsoletos descartados; evento de job não é perdido; teste com latência artificial e resposta invertida mantém status monotônico segundo a máquina de estados.

### UX-04 — Foco no diálogo de atribuição (P2)

Diálogo declara `role=dialog` e `aria-modal=true`; revisão não observou foco inicial, contenção de Tab/Shift+Tab e retorno ao acionador após fechar.

**Aceite:** abrir com foco no título/primeiro controle; Tab circula dentro; Escape fecha quando permitido; fechar restaura foco ao acionador; leitor de tela anuncia título e modal.

### UX-05 — Semântica e teclado em timeline/tabelas (P2)

Timeline é `role="img"` mas contém botões de âncoras. Tabelas têm linhas com `tabIndex` e handlers de clique; algumas reagem a Enter e outras não, e interação por espaço não está uniforme. Controles interativos dentro de linha com clique podem gerar seek não intencional.

**Aceite:** sem controles interativos dentro de papel `img`; usar estrutura semântica apropriada; ações com botão acessíveis por Tab/Enter/Espaço; regiões de tabela não anunciam ação quando não têm; leitor de tela consegue nomear e operar âncoras.

### UX-06 — Responsividade de tabelas e janela estreita (P2)

Fila e diagnósticos usam tabelas com múltiplas colunas; navegação compacta existe parcialmente, mas não há evidência de teste em janela 800x600 nem wrapper horizontal anunciado. Cortes/overflow podem esconder ações.

**Aceite:** sem overflow horizontal da página; tabelas podem rolar horizontalmente dentro de região nomeada ou se reorganizar; ação principal e status continuam visíveis a 800x600 e escala de 200%.

### UX-07 — Menu kebab recente (P2)

Os itens de menu têm role menuitem e botão acionador com `aria-haspopup/expanded`. Testar fechar ao Escape/clique externo, foco inicial e retorno, navegação por setas e comportamento ao trocar item de fila. A marcação role menu exige padrão de teclado correspondente.

**Aceite:** operar inteiramente por teclado e leitor de tela; Escape fecha; foco retorna ao acionador; estado `aria-expanded` sincronizado; ações inválidas desabilitadas sem capturar foco indevidamente.

### UX-08 — Progresso não substitui mensagem de estado (P2)

Progresso em elemento `<progress>` e regiões `aria-live` existe. Confirmar que mudanças não são anunciadas a cada frame em excesso, etapas e cancelamento são inteligíveis, e progresso indeterminado não aparece como 0% concluído.

**Aceite:** anúncio no início, mudança de etapa, conclusão, falha e cancelamento; atualização visual até 500 ms sob carga; leitor de tela não recebe spam maior que 2 anúncios/segundo por job.

### UX-09 — Texto e tradução (P2)

Buscar inconsistência real de acentuação/encoding nas duas localidades e strings fora do catálogo. Algumas suspeitas do relatório anterior podem ter sido falsos positivos de leitura com encoding incorreto; fonte atual inclui grafias UTF-8 corretas em pontos verificados. Não registrar mojibake sem inspeção UTF-8 direta.

**Aceite:** validadores de chaves pt/en, render visual de caracteres acentuados e revisão dos rótulos de ação; nenhuma string visível fora da localização exceto nome próprio/protocolo.

### UX-10 — DPI, contraste e foco (P2)

Não foram coletadas medições em 125–200% DPI, contraste, foco visível ou teclado-only no WebView2.

**Aceite:** fluxos principais operáveis sem mouse; foco visível em todo controle; contraste WCAG AA para texto normal e componentes; sem corte em 200% DPI.

## Validação de runtime ainda pendente

O WebView2/player não foi exercitado segundo a spec de fases. Realizar smoke/E2E no app instalado: selecionar mídia, gerar preview, play/pause, seek, trocar faixa, encerrar preview e confirmar remoção de proxy. Medir input-to-render p50/p95/p99 sob job ativo; não assumir paridade com browser de desenvolvimento.
