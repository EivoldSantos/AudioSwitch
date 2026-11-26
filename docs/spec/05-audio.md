# Sincronização de áudio

A referência fornece limites e a duração-alvo. Cada faixa estrangeira selecionada é decodificada, segmentada e ajustada ao mapa aprovado. Os canais e a taxa da análise devem permanecer explícitos e separados dos parâmetros de codificação da saída.

## Preparação e análise

1. Decodifique os índices absolutos configurados com libavcodec e converta via libswresample quando o fluxo exigir. O legado usa parâmetros de trabalho como 48 kHz e dois canais. Confirme por etapa se a conversão se aplica à análise ou também ao render.
2. Traduza as operações NumPy/SciPy necessárias para C++ e percorra PCM em blocos. Calcule limites com o mesmo RMS, dBFS, janelas e regras de silêncio do legado. O limiar padrão é −40 dBFS.
3. Combine os limites com âncoras validadas. Registre quais pontos foram descartados pelo filtro de duração mínima de referência, padrão 5 s. Caracterize segmentos iniciais e finais e o caso inteiramente silencioso.

## Render e medição

| Operação | Contrato |
|---|---|
| Recorte | Localize intervalos por timestamps e converta para índices de amostra de acordo com regra única |
| Ajustes de borda | Primeiro e último ajustes estão em ms e começam em zero. Positivo insere silêncio e negativo recorta na borda correspondente, antes de `atempo` |
| Velocidade | `atempo` maior que 1 acelera. Descubra o fator inicial por duração e preserve a política de iteração, limitação e medição |
| Iteração | Compare duração produzida em amostras. O helper legado traz até três iterações e alvo de 5 ms; congele os parâmetros efetivos de cada chamada |
| Concatenação | Normalize formatos e bases temporais. Trate padding de segmentos e atraso de referência conforme as fixtures |
| Codificação | AAC 192k por padrão no mux do legado. Modo `copy` refere-se à faixa intermediária sincronizada e só é aceito se o contêiner suportar |

O atraso aplicado no áudio para alinhar à faixa de referência não é somado às legendas textuais. Sincronize todas as faixas escolhidas com os mesmos segmentos de vídeo. Preserve idioma por faixa e guarde duração, ajustes e avisos por stream.

## Falhas e gate

Valide taxa e canais, intervalos positivos, limites de memória e disponibilidade do codec. Cancelamento interrompe o trabalho entre blocos ou segmentos e deixa artefatos apenas em staging do job. Se uma faixa solicitada falhar, apresente o índice e o estágio. O comportamento de aceitar saída parcial deve ser explícito e não pode passar silenciosamente como sucesso integral.

Compare durações, contagens de amostra, limites detectados e pontos de referência audíveis. Teste mono, estéreo, multicanal, PTS inicial não nulo, ausência de silêncio, silêncio integral, drift, corte e várias faixas.
