# Plano de melhorias

## Objetivo e restrições

Ordenar as correções e melhorias validadas em [achados.md](achados.md) em entregas executáveis. Este documento não implementa nada, não substitui a fase 7 (aceite em Windows limpo, fora do escopo) e não declara nenhum ganho de desempenho: os critérios de aceite são os dos documentos de domínio, citados por ID para que não divirjam.

## Princípios de ordem

1. **Integridade e recursos primeiro.** Os três P0 acontecem em todo job com a configuração padrão: disco cheio de temporários (E17), picos de RAM proporcionais ao tamanho da entrada (E27) e sobrescrita sem consentimento (E04).
2. **Estado coerente antes de estresse.** O lote de 100 só faz sentido depois que IDs, retomada, comandos e persistência estiverem corretos.
3. **Medir antes de otimizar.** As entregas de desempenho (fase F) só começam com a linha de base da fase E; cada uma precisa de JSON de perfil mostrando ganho sem regressão de goldens.
4. **Uma entrega, um conjunto de testes.** Toda entrega inclui o teste automatizado ou o roteiro descrito no critério de aceite.

## Fase A — Integridade (P0)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S01 | Diretório de trabalho com remoção RAII e limpeza de órfãos com manifesto | E17 | MTR-01 |
| S02 | Chave de cache em streaming por impressão digital amostrada, calculada uma vez, sem salvar com `useCache=false` | E27 | MTR-02 |
| S03 | Remover `overwrite \|\| true` e preservar `overwrite` na retomada; conflito vira `output_exists` | E04 | MTR-03 |

## Fase B — Fila e estado (P1)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S04 | Retomar, tentar de novo e aprovar passam pelo scheduler; comando volta na hora | E06 | ST-01 |
| S05 | Limpar comandos obsoletos; exclusão de job ativo espera o worker; `cancelling` não é sobrescrito | E32 | ST-02 |
| S06 | ID opaco gerado no core; `SxxExx` vira campo de exibição; bloqueio de reentrada nos botões | E35, E07 | ST-03, UX-03 |
| S07 | `store::open` sem estado parcial; erros de `upsert` propagados; RAII de statements | E14 | ST-04 |
| S08 | Recuperação só marca `completed` com marcador de publicação | E34 | ST-05 |
| S09 | Tabela de transições única, validada no core e usada pela UI; reserva atômica de vaga | ST-07 | ST-07 |

## Fase C — Robustez de mídia (P1)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S10 | `read_packet` distingue EOF de erro nos oito laços; erro de `send_packet` tratado | E03 | MTR-04 |
| S11 | Abertura de arquivos auxiliares em UTF-16, caminhos longos e erros de `ensure_dirs` | E16 | MTR-07 |
| S12 | `CancelToken` em matching, uniforme, sync, legendas, encode, remux, chave de cache e preview | E01 | MTR-05 |
| S13 | Preview atômico com JSON lateral (clipes, faixa), sem fallback de faixa, deduplicado, com retenção | E31, E05, E39 | MTR-10 |

S12 depende de S05 para que um cancelamento rápido também respeite a exclusão. S13 é pré-requisito de S14.

## Fase D — Correção funcional da UI (P1)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S14 | Conversão preview ↔ referência pelo mapa de clipes; rascunho de âncoras protegido do polling; chave estável; `eslint-plugin-react-hooks`; primeiros testes de frontend (Vitest + Testing Library) | E29, E30 | UX-01, UX-02 |
| S15 | Para cada opção sem efeito: implementar com teste ou remover; legenda externa remapeada e incluída no mux; diálogo de salvar e "sobrescrever" no modo single | E36, E47 | ST-12, UX-11 |

## Fase E — Linha de base de observabilidade

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S16 | Temporizadores por etapa, contadores de processo e JSON de perfil; corpus versionado; primeira linha de base com cinco rodadas | — | [benchmarks.md](benchmarks.md): formato do relatório e protocolo; custo de instrumentação < 2% do tempo total |

Sem S16, nenhuma entrega da fase F pode ser aceita.

## Fase F — Desempenho e recursos (P1/P2, condicionado à medição)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S17 | Liberar PCM da referência cedo, mover em vez de copiar, `write_wav` em streaming, sync por segmento; `lowMemory` efetivo ou removido | E02 | MTR-06 |
| S18 | Um passe de demux para faixas estrangeiras e legendas; limites no PCM em memória; contexto reutilizado na amostragem uniforme | E38 | MTR-08 |
| S19 | PNG só para quadros casados (se mantiver paridade); orçamento global de threads | E08 | MTR-09 |
| S20 | Comandos de disco/FFmpeg/SQLite assíncronos; eventos de job em vez de polling; `pump_queue` por sinal; enfileiramento de lote numa transação; estado da UI sem re-renderização desnecessária | E33, E48 | ST-06, UX-13 |

## Fase G — UX, acessibilidade e demais defeitos (P2/P3)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| S21 | Diálogos com `<dialog>`, menu kebab no padrão APG, semântica e teclado da revisão, foco visível, alvos ≥ 24 px | E11, E22, E12 | UX-08, UX-09, UX-07 |
| S22 | Tamanho mínimo de janela, tabelas com rolagem, validação em 100–200% de escala | E21 | UX-10 |
| S23 | Progresso nativo por etapa, enviado pelos eventos de S20 | E23 | UX-05 |
| S24 | Preview com o estrangeiro sincronizado nas janelas dos clipes | E46 | UX-06 |
| S25 | `localStorage` versionado e validado; `ErrorBoundary` com restauração | E20 | ST-11 |
| S26 | Textos traduzidos, datas no `row_json`, ações redundantes e itens inalcançáveis removidos | E42 | UX-12 |
| S27 | Escopo do `asset:` restrito; validação em `read_text_file`/`write_text_file` | E44 | UX-15 |
| S28 | Avisos de legenda, CSV e cache no resultado do job | E37 | MTR-11 |
| S29 | Matriz de preservação de mídia; MP4 com legenda de texto; validação de `.sup` | E24 | MTR-12 |
| S30 | Descarte de resultado de probe obsoleto | E10 | UX-04 |

## Validação (sem implementação nova)

| ID | Entrega | Achados | Aceite |
|---|---|---|---|
| V1 | Checklist do player e da montagem no WebView2 | E19 | UX-14 |
| V2 | Lote de 100 com falhas injetadas, reinício e série de memória e handles | E18 | ST-10 |
| V3 | Mensagem de `std::exception` preservada no envelope ABI | E15 | ST-09 |
| V4 | Mutexes do Rust tolerantes a envenenamento | ST-08 | ST-08 |
| V5 | Limite de 4 GiB do WAV recusado ou RF64 | E45 | MTR-13 |

V1 depende de S13 e S14; V2 depende das fases A e B e de S12. V3 a V5 são independentes e pequenas.

## Dependências principais

- S01, S02 e S03 são independentes entre si e podem ser feitos em paralelo.
- S04 → S05 → S09: a retomada pelo scheduler simplifica a limpeza de comandos e a máquina de estados.
- S06 antes de S13: o nome do preview depende de ID único.
- S13 → S14 → V1: a UI precisa do mapa de clipes, e o checklist precisa da UI correta.
- S16 → S17, S18, S19, S20.
- S20 → S23: o progresso nativo usa o canal de eventos.

## Critérios globais

- Todos os goldens existentes (37 áudio, 12 WAV, 71 legendas, 34 CSVs, 36 âncoras, mux) continuam idênticos em toda entrega.
- Falha em qualquer etapa preserva a saída anterior byte a byte.
- Entregas de desempenho seguem a regra de aceitação de [benchmarks.md](benchmarks.md): cinco rodadas, mesmo hardware, mediana e MAD, nenhuma regressão escondida em média.
- Nenhuma otimização troca qualidade, integridade ou estabilidade por percentuais.

## Mapa da versão anterior

| Antigo | Agora | Mudança |
|---|---|---|
| S01 observabilidade (P0) | S16 | Continua obrigatório antes de desempenho, mas não bloqueia as correções de integridade, que não dependem de medição |
| S02 overwrite e commit transacional | S03 | O commit já é atômico (`MoveFileExW` sem substituição); basta propagar a opção |
| S03 EOF | S10 | P0 → P1: exige falha de I/O durante o job |
| S04 cancelamento | S12 | Escopo corrigido: áudio e cenas já cancelam |
| S05, S06 memória e `lowMemory` | S17 | Unificados |
| S07 scheduler global de preview | S13 | O preview já é serializado por `g_mux_lock`; os defeitos reais são arquivo parcial e faixa errada |
| S08, S09 threads e quadros | S19 | Condicionados a perfil |
| S10, S11 ID no erro e double submit | S04, S06, S09 | Causa real: retomada fora do scheduler e IDs não únicos |
| S12 polling | S20 | Ampliado para comandos síncronos na thread principal |
| S13 temporários | S01 | P1 → P0: nada é removido hoje |
| S14 lote | V2 | Mantido, depois das fases A e B |
| S15 WebView2 | V1 | Mantido, com checklist concreto |
| S16 ABI, caminhos, SQLite | V3, S11, S07 | Separados por natureza |
| S17 semântica de mídia | S29 | Mantido |
| S18, S19 acessibilidade e janela | S21, S22 | Mantidos, com evidência por componente |
| S20 mensagens | S26 | Anúncios de `aria-live` removidos (sem evidência de excesso) |
| S21 estado da UI | S25 | Mantido |
| S22 README | — | Obsoleto: o README já reflete as fases |
| — | S02, S08, S14, S15, S24, S27, S28, S30 | Novos |
