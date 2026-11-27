# Auditoria técnica — AudioSwitch

**Revisão:** 27/11/2026, sobre o commit `1387520` com as alterações locais da árvore de trabalho.
**Escopo:** validação das auditorias anteriores contra o código-fonte e auditoria independente do motor, previews, fila, concorrência, recursos, UI/UX, acessibilidade, WebView2 e tratamento de erros.
**Fora do escopo:** implementar melhorias, executar builds, testes ou benchmarks e a fase 7 (aceite do instalador em Windows limpo).

## Estado do produto

As fases 0 a 6 estão implementadas e a fase 7 está pendente (`README.md` da raiz e `docs/spec/15-sequencia-de-implementacao.md`). O player de preview nunca foi exercitado dentro do WebView2 (`15-sequencia-de-implementacao.md:144`). A divergência de README apontada na versão anterior não existe mais.

## Método

Cada apontamento anterior foi conferido no código e recebeu um veredito: confirmado, corrigido (problema real com causa, escopo ou prioridade diferentes) ou removido (incorreto, obsoleto ou duplicado). Em seguida, os mesmos arquivos foram revisados para achados novos. Toda afirmação de defeito cita arquivo, linha e função; estimativas de custo são calculadas a partir do código e marcadas como estimativas. Fontes e limites estão em [evidencias.md](evidencias.md).

## Legenda

- **Prioridade:**
  - **P0:** integridade de dados ou de recursos em todo job com a configuração padrão. Bloqueia otimizações e release.
  - **P1:** impacto direto no resultado ou na operação.
  - **P2:** qualidade, desempenho ou acessibilidade com contorno.
  - **P3:** robustez sem impacto observado.
- **Natureza:**
  - **defeito:** decorre do código lido.
  - **defeito provável:** depende de comportamento de plataforma ainda não reproduzido.
  - **hipótese:** mecanismo plausível, sem medição.
  - **lacuna:** critério sem evidência.
  - **risco:** defesa em profundidade.

## Índice

- [Achados consolidados](achados.md): catálogo único (E-IDs) com veredito, prioridade e item de domínio.
- [Motor de processamento](auditoria-motor.md): MTR-01 a MTR-13.
- [Estabilidade, fila e arquitetura](auditoria-estabilidade.md): ST-01 a ST-12.
- [UI/UX, acessibilidade e WebView2](auditoria-ui-ux.md): UX-01 a UX-15.
- [Linha de base, metas e metodologia](benchmarks.md): estimativas analíticas, pontos de medição e protocolo.
- [Plano de melhorias](plano-melhorias.md): entregas S01 a S30 e validações V1 a V5, em fases.
- [Evidências e limites](evidencias.md).
- [Segunda revisão (27/11/2026)](segunda-revisao-2026-11-27.md): preview e persistência da UI sobre a implementação em andamento; R1 a R8.

## O que mudou em relação à versão anterior

**Corrigido:**
- **Temporários:** a versão anterior dizia que eram limpos nas rotas normais. Nenhum arquivo do diretório de trabalho é removido (E17), o que subiu o item para P0.
- **Cancelamento:** já funciona na extração de áudio e de cenas. Falta nas demais etapas longas (E01).
- **Preview:** não está "fora do orçamento de concorrência", porque é serializado com o mux. Os defeitos reais são arquivo parcial tratado como pronto e faixa trocada (E31, E05).
- **Retomada:** o ID preso em `running` só acontece em falha da ponte. O problema principal é a retomada rodar fora do scheduler e sem proteção contra duplicidade (E06).
- **Commit:** `MoveFileExW` sem substituição já é atômico. Basta remover o `overwrite || true` (E04).
- **Fronteira C ABI:** está protegida por `guarded`; o item caiu para P3 (E15).
- **Progresso:** o "400 ms" citado como linha de base é o período do scheduler, não o progresso (E23).

**Removido:**
- Contraste insuficiente: todas as razões passam AA.
- Excesso de anúncios `aria-live`.
- README divergente.
- Itens duplicados entre documentos.

**Novo:**
- Hash de cache que carrega os arquivos de mídia inteiros na RAM (E27).
- Revisão de âncoras que confunde o tempo do preview com o da referência (E29).
- Edições de âncora sobrescritas a cada segundo, e campo que perde o foco a cada tecla (E30).
- Comandos de controle obsoletos e exclusão de job em execução (E32).
- IDs de job que colidem (E35).
- Recuperação que marca como concluído um job que não terminou (E34).
- Opções da UI que o motor ignora (E36).
- Caminhos com acento nos arquivos auxiliares (E16).
- Erros engolidos (E37).
- Ausência de preview sincronizado (E46).
- Saída e sobrescrita no modo single (E47).
- Escopo do protocolo `asset:` (E44).
- Re-renderização da árvore inteira (E48).
- WAV acima de 4 GiB (E45).

## Conclusões consolidadas

1. **O maior risco hoje é de recursos e integridade, não de velocidade.** Com a configuração padrão, cada episódio de 45 min deixa cerca de 1,56 GB de WAVs ao lado da saída (E17). A chave de cache lê os dois arquivos de mídia inteiros para a RAM duas vezes (E27). O mux sempre sobrescreve o destino (E04). As três correções são pequenas e locais e vêm antes de qualquer otimização.
2. **A fila precisa de uma máquina de estados explícita.** Retomada fora do scheduler, comandos que sobrevivem ao job, IDs que colidem entre lotes, persistência que falha em silêncio e recuperação otimista (ST-01 a ST-05, ST-07) independem de carga e tornariam inválido qualquer teste de lote de 100 feito antes da correção.
3. **A revisão de âncoras não é confiável.** O preview é uma montagem de 6 clipes tratada como se fosse a linha do tempo inteira, as edições se perdem em 1 s e não existe preview do áudio sincronizado (UX-01, UX-02, UX-06). Corrigir isso exige propagar o mapa de clipes do core até a UI.
4. **Desempenho continua sem medição.** As estimativas apontam onde medir primeiro: hash do cache, PCM integral (≈ 6,9 GB de pico em 2 h) e cerca de 25 GB lidos por job contra 7,5 GB de mínimo. Nenhuma otimização da fase F do plano entra sem a linha de base da entrega S16.
5. **Acessibilidade e responsividade têm defeitos pontuais.** Diálogos, menu, linha do tempo, foco visível, alvos pequenos e janela sem tamanho mínimo têm correção local. O contraste está adequado.
6. **WebView2 e lote longo continuam sem validação** (UX-14, ST-10). Os roteiros estão definidos e dependem das correções anteriores.

Os documentos não têm conflitos entre si: cada problema tem um único E-ID em [achados.md](achados.md), um único item de domínio com o critério de aceite e uma única entrega no [plano](plano-melhorias.md) que remete a esse critério.
