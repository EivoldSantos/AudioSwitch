# Evidências e limitações da auditoria

## Fontes consultadas

- Repositório AudioSwitch: `apps/desktop/src`, `apps/desktop/src-tauri/src/main.rs`, `core/src` e testes/goldens.
- Specs locais, em especial `docs/spec/15-sequencia-de-implementacao.md`.
- Transcript `cursor_specification_implementation_con.md`, fornecido pelo usuário: fases concluídas, correções recentes, artefato de instalação e validações pendentes.
- Relatório independente do motor baseado em inspeção estática.
- Relatório independente de estabilidade: defeito no estado global de abertura do SQLite, erros de persistência ignorados no batch, estado de validação do WebView2/instalador e limites de evidência de lote.
- Análise anterior de UI que apontou corrida de probe, double-submit, polling, acessibilidade, tabelas estreitas e foco de modal.

## Evidência de mudanças recentes

O código atual tem componente `Kebab` em `screens/queue.tsx`; `previewBusy`, indicador de progresso e painel de progresso de job em `screens/diagnostics.tsx`; `preview_is_ready`, leitura de progresso e geração de preview em `src-tauri/src/main.rs`. O transcript, conforme resumo do trabalho, confirma que as fontes atuais correspondem às fontes usadas para o artefato de build em algumas alterações de UI/motor. Isso não substitui validação funcional no WebView2.

## Resultados funcionais numéricos já registrados

- 37 casos de áudio: duração dentro de 5 ms do oráculo.
- 12 casos WAV: samples idênticas nos limites verificados.
- 71 streams de legenda comparados.
- 34 CSV de segmentos idênticos.
- Mux: subset reporta quatro capítulos, attachment com SHA-256 igual e teste de reentrância serializada.

## Defeito adicional confirmado por revisão independente

`store.cpp::open` pode deixar conexão e path globais configurados após erro ao criar schema; reabrir o mesmo path pode retornar sucesso pelo atalho sem validar schema. `run_batch` não propaga falha de abertura e `save_row` ignora o retorno de upsert. É risco direto para recuperação de job e precisa de cenário de falha SQLite antes de aceitar estabilidade do lote. A bridge revisada usa `guarded` e libera a string nativa no caminho observado; portanto a recomendação é ampliar cobertura de ABI, não afirmar que há exceção conhecida cruzando a fronteira.

Esses valores representam cobertura/resultado das fixtures e são citados como aparecem nos registros. Não permitem extrapolar para codecs, tamanhos ou combinações não testados.

## Resultado de performance atual

Nenhum resultado atual de benchmark de throughput/tempo/CPU/RAM/I/O foi encontrado nos registros consultados. Não há hardware e corpus de performance versionados, nem cinco repetições com estatística. Todos esses baselines ficam **pendentes de coleta**; tabela e método estão em `benchmarks.md`.

## Lacunas de validação

- Não executados testes, benchmarks, builds ou stress nesta auditoria.
- Player/preview final no WebView2 não validado segundo spec de fase.
- Lote real de 100 arquivos, restart durante lote e soak de memória não demonstrados.
- Cleanup pós-crash/force-kill não provado.
- Ausência de medição de cancelamento por fase, eventos progress e input latency.
- Instalador não verificado numa instalação limpa e CI do GitHub não executado segundo transcript. Fase 7 não faz parte desta solicitação.

## Revisores

O revisor independente do motor completou revisão estática e trouxe MTR-01 a MTR-06; nenhum teste foi executado. Um subagente designado para UI recusou a tarefa; a consolidação de UI então usa inspeção direta e relatório UI anterior. A conclusão dos revisores restantes não alteraria a distinção entre defeitos estáticos e métricas não medidas. Nenhum achado é apresentado como consenso que não ocorreu.

## Como tratar severidade

P0 indica risco de integridade que bloqueia otimizações/release até ser resolvido e verificado; não significa que tenha sido implementado nesta etapa. Os demais achados distinguem defeitos demonstráveis, riscos condicionais e lacunas de validação. Linha específica não substitui reproducer/critério do plano.
