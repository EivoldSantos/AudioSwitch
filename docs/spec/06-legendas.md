# Legendas e mapeamento de tempo

## Tipos

| Tipo | Pipeline |
|---|---|
| SRT | Parse de blocos, ajuste dos dois timestamps, preservação do texto e escrita com precisão de milissegundos |
| ASS/SSA | Preserve cabeçalho, estilos, ordem de campos e conteúdo de eventos. Ajuste apenas os tempos dos diálogos cobertos, com a precisão do formato |
| PGS e VobSub | Preserve o comportamento bitmap do legado, em passthrough sem aplicar o retiming textual. Indique essa condição no diagnóstico |
| Outros | Inspecione o codec, use extração/conversão correspondente do legado quando suportada e registre eventual perda de estilo ou incompatibilidade |

## Mapeamento textual

1. Escolha o segmento cujo intervalo estrangeiro semiaberto contém o timestamp de início da legenda.
2. Aplique o fator `duração_ref / duração_estrangeiro` ao início e fim relativos ao começo do segmento. Some o começo correspondente na referência.
3. Limite timestamps negativos a zero. Preserve outros campos e converta para a precisão do arquivo apenas na serialização.
4. Registre descarte de entradas fora do mapa com índice e motivo. Aplique a regra inclusive quando a entrada começa após o último segmento.

O legado escolhe o segmento pelo início. Se a legenda atravessa uma borda, ambas as pontas são transformadas com esse mesmo segmento. Qualquer mudança nessa política precisa de decisão posterior e fixture de regressão. O atraso de áudio fica fora da fórmula.

## Saída e erros

- Enumere legenda embutida pelo índice absoluto e exponha idioma, nome, codec e flags. Legenda externa selecionada no desktop segue o mesmo contrato de mapeamento.
- Preserve as faixas da referência conforme o plano de mux. Adicione as novas faixas com seus metadados coerentes com a seleção.
- Gerencie formatos bitmap que exigem artefatos associados. Confirme a matriz real de extração do legado antes de declarar suporte.
- O diagnóstico diferencia parse inválido, codec incompatível, faixa vazia e descarte por timestamp. Evite sucesso aparente com arquivo malformado.

Gate com SRT Unicode, ASS com tags e vírgulas no texto, início exatamente na borda, evento atravessando segmentos, legenda sem ponto correspondente e passthrough bitmap. Compare conteúdo, tempos e flags.
