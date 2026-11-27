# Auditoria técnica — AudioSwitch

**Data da revisão:** 26/11/2026  
**Escopo:** auditoria estática do repositório atual, com o transcript recente de implementação como contexto.  
**Fora do escopo:** implementação de melhorias, execução de benchmarks/testes e fase 7 (instalador/licença).

## Estado observado

As specs locais declaram as fases funcionais 0–6 concluídas. O transcript registra correções recentes para menu de ações da fila, cache/estado do preview e progresso de jobs/preview. O código atual contém esses elementos. O transcript também registra que o instalador ainda não foi validado numa instalação limpa do Windows e que o workflow do GitHub Actions não foi executado; esses pontos permanecem fora desta etapa.

O README de produto tem informação antiga que descreve a aplicação como uma fatia inicial, em conflito com as specs mais recentes e o estado de fases 0–6. Tratar documentação de release como fonte conflitante até reconciliá-la.

## Como ler os resultados

- **Demonstrado no código:** controle/fluxo estático reproduzível por inspeção; impacto em runtime ainda pode depender das condições de entrada.
- **Hipótese de desempenho:** mecanismo potencial identificado, sem dados para dizer se é gargalo dominante.
- **Lacuna de validação:** não existe evidência suficiente para declarar o critério aprovado.
- A auditoria não declara conformidade com metas percentuais sem baseline medido.

## Revisão independente

Revisores independentes confirmaram riscos do motor e um defeito concreto de persistência: falha na criação do schema SQLite deixa estado global que pode fazer uma reabertura do mesmo caminho reportar sucesso, e `run_batch` não propaga falhas de abertura/upsert. Também foram confirmados cancelamento ausente em operações longas, grandes buffers/cópias PCM, leitura negativa tratada como EOF e overwrite forçado. Revisores não executaram testes/benchmarks. A análise de UI complementa inspeção estática e relatório anterior; achados são deduplicados abaixo.

## Índice

- [Achados consolidados por ID](achados.md)
- [Auditoria do motor](auditoria-motor.md)
- [Auditoria de UI/UX](auditoria-ui-ux.md)
- [Estabilidade e arquitetura](auditoria-estabilidade.md)
- [Baseline, metas e reprodução de benchmarks](benchmarks.md)
- [Spec consolidada de melhorias](plano-melhorias.md)
- [Evidências e limitações](evidencias.md)

## Prioridades

- **P0:** integridade ou estabilidade bloqueante; tratar antes de otimizações arriscadas.
- **P1:** risco alto de dados, cancelamento, consumo ou fluxo principal.
- **P2:** confiabilidade operacional, UX, acessibilidade ou validação importante.
- **P3:** refinamento de manutenção/documentação.

Impacto, complexidade e risco estão classificados como baixo/médio/alto e são estimativas de engenharia, não medições.
