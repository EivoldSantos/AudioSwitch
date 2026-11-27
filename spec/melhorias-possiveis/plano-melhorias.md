# Spec consolidada de melhorias

## Objetivo e restrições

Preparar execução futura de melhorias para desempenho, estabilidade e experiência. Esta auditoria não implementa mudanças, não roda fase 7 e não declara benchmark concluído. A ordem começa por medições e proteção de integridade; metas de velocidade não superam qualidade de mídia ou confiabilidade.

## Catálogo priorizado

| ID | Prioridade | Impacto | Complexidade | Risco principal | Critério objetivo de aceite |
|---|---:|---|---|---|---|
| S01 Observabilidade por fase e baseline | P0 | alto | médio | overhead/medição inconsistente | JSON contém hardware, build, config, hashes, tempos por fase, CPU, RAM pico, threads, I/O, qualidade e temporários; overhead do profiler <2%; cinco rodadas comparáveis |
| S02 Corrigir overwrite e publish transacional | P0 | muito alto | baixo/médio | regressão em replace/rollback | overwrite=false nunca substitui destino criado durante job; SHA-256 preservado; overwrite=true tem commit atômico ou rollback comprovado |
| S03 Propagar erro de leitura distinto de EOF | P0 | alto | médio | tolerância incorreta a mídia malformada | falha injetada em áudio/mux/preview não publica; estado failed com erro original; destino anterior intacto |
| S04 Cancelamento intrafase | P1 | alto | alto | corrupção ou deadlock ao interromper codec | p95 <2 s em decode, matching, áudio e mux; staging removido e output preservado; sem worker consumindo CPU após confirmação |
| S05 Limitar memória do áudio | P1 | alto | alto | regressão numérica/codec lookahead | PCM em blocos/reuso buffers; paridade sample/golden; caso 2h s16 48k estéreo atinge pico <=1,25× um PCM completo e tempo <=+5% da referência |
| S06 Fazer `lowMemory` efetivo ou removê-lo | P1 | médio/baixo | baixo/médio | preferência enganosa | configuração altera estratégia mensuravelmente; ou não é exposta como opção. Teste prova ambas as configurações e resultados |
| S07 Scheduler global de jobs e preview | P1 | alto | médio/alto | starvation/fila lenta | total de jobs+preview dentro de orçamento configurado; previews duplicados coalescidos e obsoletos canceláveis; p95 UI <100 ms |
| S08 Limitar threads internas e concorrência | P1 | alto | médio | subutilização em hardware maior | sweep 1/2/4/8 executado; configuração recomendada documentada pelo throughput sob limite de RAM; sem integridade regressiva |
| S09 Reduzir retenção de frames com orçamento | P1 | alto | alto | cache aumenta I/O/tempo | corpus longo reduz RAM >=20% quando possível, tempo não piora >5%, mesmos goldens; cache tem limite e métrica |
| S10 Recuperar ID/estado no erro de resume | P1 | alto | baixo | estado diverge entre Rust/UI | remoção do ID em todos os caminhos, erro visível e retry funcional sem reinício |
| S11 Prevenir double-submit e impor transição/idempotência | P1 | alto | baixo/médio | bloquear ação válida/duplicação entre camadas | double-click/Enter cria um job; comandos repetidos não duplicam side effects; estados legais documentados e verificados |
| S12 Coalescer polling e descartar resposta obsoleta | P1 | médio/alto | baixo/médio | estado pode ficar desatualizado | no máximo uma consulta pendente por recurso; respostas com generation antiga descartadas; sem regressão de estado e progresso p99 <=500 ms |
| S13 Robustez temporários e crash recovery | P1 | alto | médio/alto | exclusão de arquivo alheio | 100% dos temporários próprios removidos em sucesso/falha/cancel; órfãos próprios recuperados após crash; nenhum output final apagado |
| S14 Batch 100 + restart e soak | P1 | alto | médio | leak/estado SQLite | 100/100 outcomes esperados; uma falha não aborta independentes; reinício recupera fila; sem crescimento contínuo de memória/handles após aquecimento |
| S15 Teste runtime WebView2/player | P1 | alto | médio | comportamento real difere de browser | open/play/seek/troca de track/encerrar proxy passam em app; input p95 <100 ms; sem proxy/arquivo órfão |
| S16 Validação ABI/paths/SQLite por falha | P1 | alto | médio/alto | FFI, Unicode e disco cheio | exceção não cruza ABI; falha ao criar schema não deixa `open` reportar sucesso na reabertura; `run_batch`/upsert propagam erro; fuzz/path UNC+Unicode/permissão e SQLite busy/disk-full não derrubam app; handles liberados |
| S17 Semântica de mídia/copy matrix | P1 | alto | alto | perda de metadados/stream | formatos suportados inventariados; copy preserva payload quando esperado; recodificação indicada com motivo; capítulos/tags/attachments/streams conforme policy |
| S18 Acessibilidade teclado e leitor de tela | P2 | médio/alto | médio | markup custom incompatível | fluxo completo sem mouse; menu Escape/setas/foco; diálogo prende/restaura foco; timeline corretamente nomeada; WCAG AA verificado |
| S19 Janela estreita e DPI | P2 | médio | baixo/médio | ocultar ação/contexto | viewport 800x600 e escala 200% sem corte de controles essenciais ou overflow de página; tabelas com região scroll acessível |
| S20 Mensagens progress/status e localização | P2 | médio | baixo | spam/perda de anúncio ou tradução | mensagens de início/etapa/terminal claras; <=2 anúncios/s/job; chaves pt/en completas; acentos verificados em runtime |
| S21 Migração/retensão de estado UI | P2 | médio | médio | perda de projetos/config | dados inválidos/antigos recuperam; schema versionado; sem apagar output; volume sintético 10 mil sem congelar UI |
| S22 Reconciliar README/spec/transcript | P2 | médio | baixo | instrução errada/release confusa | uma fonte de estado concordante; fases 0–6 e fase 7 descritas conforme evidência; WebView2/CI/instalação limpa explicitamente como não validados |

## Dependências e ordem sugerida

1. S01 antes de ajuste de desempenho; em paralelo, corrigir S02/S03 por serem integridade.
2. S04, S10, S11 e S13 fecham cancelamento/estado/saída antes do stress batch.
3. S05–S09 e S12 com benchmark, variando concorrência e carga de preview; não otimizar cache/threads sem perfil.
4. S14–S17 e S15 validam lote, formato e integração no runtime real.
5. S18–S21 validam UI/UX/responsividade e persistência.
6. S22 consolida documentação. A fase 7 continua explicitamente excluída desta spec de auditoria.

## Critérios globais

- Todos os casos funcionalmente equivalentes aprovados e output antigo preservado em falhas.
- Cinco ou mais repetições baseline/candidato sob mesmo hardware, hashes, configuração e modo de cache.
- Reportar mediana e MAD, todos os samples e picos; ganho não pode ocultar regressão por codec/arquivo.
- Meta inicial de tempo -20%, throughput +25%, RAM -20%, CPU -15%, UI p95 <100 ms, progresso p99 <=500 ms e cancel p95 <2 s, condicionada à viabilidade física.
- Nenhuma otimização pode trocar qualidade, integridade ou confiabilidade por percentuais artificiais.
