# Matching visual, âncoras e segmentação

Uma âncora liga um timestamp do vídeo de referência a um timestamp do estrangeiro. O resultado precisa ser reproduzível com a mesma versão, entradas e parâmetros. Guarde junto ao ponto a origem, o score bruto quando aplicável, sua situação e as evidências de frame disponíveis.

## Algoritmos a portar

| Algoritmo | Regra de implementação |
|---|---|
| Anchor-and-follow | Extraia candidatos de mudança de cena. Porte a janela de busca, a ordenação dos candidatos e a atualização da posição esperada do legado |
| Preciso | Preserve a busca mais ampla/densa e a seleção final do legado mediante fixtures de comparação |
| Redimensionamento | Base 640×360 no matching principal. O modo de manter aspecto preserva proporção com altura de referência. Caracterize interpolação, recorte e centralização |
| Score | Use `TM_CCOEFF_NORMED` e preserve a escolha da imagem modelo, posição do máximo e regra de limiar |
| Deduplicação | Porte pHash e distância de Hamming. `-1` desabilita a etapa. Valide hash em fixtures com imagens pequenas, letterbox e quadros escuros |
| Coerência temporal | Porte o filtro de sequência e os critérios de descarte. Registre antes/depois para depuração |
| Uniforme | Estime o timestamp estrangeiro, extraia candidatos próximos, aplique gate de qualidade e aceite por score. Registre as posições de amostra reais |

## Defaults legados

- Cena `0.25`, score de matching `0.7`, distância de pHash `4`. Modo preciso e manter aspecto ficam desativados por padrão.
- Amostragem uniforme desativada com intervalo `0`. Quando habilitada, alvo 854×480, recorte central 70%, score mínimo 0,7, variância 150, Laplaciano 40, mínimo 300 pixels de borda, cinco candidatos e janela de ±45 segundos. Confirme como intervalos de amostragem são redistribuídos no vídeo.
- Gramática de pontos forçados e critérios do modo exclusivamente manual devem ser caracterizados com testes da CLI atual.

## Precedência e edição

Pontos manuais válidos têm prioridade sobre candidatos automáticos conflitantes. Modo somente manual ignora matching automático. No editor, bloquear adição ou alteração que produzir ordem temporal inválida, intervalos nulos ou timestamp fora da mídia; indicar os pontos conflitantes e preservar a revisão anterior. Para reproduzir a entrada CLI, compare explicitamente as regras de aceitação e mensagens do legado.

Default de projeto: o conjunto aprovado é um snapshot imutável. Editar gera nova revisão, recalcula os segmentos e invalida saídas dependentes. A confiança é exibida como score do algoritmo e origem, sem apresentá-la como probabilidade estatística. Pontos rejeitados ficam acessíveis no diagnóstico com motivo.

## Segmentos e precisão

Tenha dois intervalos por segmento, um por mídia. O mapeamento linear leva os dois extremos estrangeiros aos extremos da referência, com taxa `duração_estrangeiro / duração_referência` para áudio. Preserve a base de tempo nativa e centralize conversão para tempo de UI. Em limite compartilhado, vincule seleção ao intervalo seguinte quando intervalos forem semiabertos. Bordas, extrapolação, cortes, normalização e filtro de duração mínima devem ser confrontados com o legado antes de liberar o render.

Aceite com offset constante, drift, cortes, frames repetidos, score empatado, ausência de candidatos e substituição manual. Com a mesma configuração, compare as escolhas e os motivos de rejeição.
