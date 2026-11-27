# Implementação de upmix automático de áudio — Audio Switch

Gostaria de implementar uma nova funcionalidade no Audio Switch utilizando o próprio FFmpeg: a conversão automática de faixas de áudio estéreo (2.0) para áudio surround 5.1, através da técnica conhecida como **Stereo-to-Surround Upmixing**.

## 1. Objetivo

Permitir que o usuário transforme uma faixa estéreo em uma faixa surround 5.1 de maneira totalmente automatizada, sem precisar possuir conhecimentos técnicos de engenharia de áudio.

O objetivo não é simplesmente duplicar os dois canais originais para seis canais, mas utilizar os recursos de processamento digital de sinais (DSP) disponíveis no FFmpeg para analisar e redistribuir o conteúdo sonoro, proporcionando uma experiência mais imersiva, principalmente em filmes e séries.

## 2. Implementação utilizando FFmpeg

O FFmpeg disponibiliza um filtro nativo chamado `surround`, que permite realizar upmix utilizando informações espaciais, frequências e relações entre os canais do áudio original.

Documentação oficial:
https://ffmpeg.org/ffmpeg-filters.html#surround

Exemplo de conversão para Dolby Digital 5.1:

`ffmpeg -i audio.wav -af "surround=chl_out=5.1" -c:a ac3 -b:a 640k audio_5_1.ac3`

Exemplo de conversão para Dolby Digital Plus 5.1:

`ffmpeg -i audio.wav -af "surround=chl_out=5.1" -c:a eac3 -b:a 640k audio_5_1.eac3`

Esses comandos são referências iniciais. Analise os demais parâmetros disponíveis no filtro `surround` e determine quais configurações são mais adequadas para conteúdo cinematográfico.

Não se limite a implementar os comandos apresentados. Investigue os recursos disponíveis na versão do FFmpeg utilizada pelo projeto e procure obter a melhor qualidade sonora possível sem comprometer excessivamente o desempenho.

## 3. Processamento dos canais

O algoritmo deverá buscar uma distribuição equilibrada entre os seis canais:

- **FL:** frontal esquerdo.
- **FR:** frontal direito.
- **FC:** central, priorizando diálogos e conteúdos sonoros centralizados.
- **SL/BL:** surround esquerdo.
- **SR/BR:** surround direito.
- **LFE:** efeitos de baixa frequência.

Avalie a possibilidade de configurar automaticamente:

- Separação espacial dos canais.
- Intensidade dos canais surround.
- Extração de conteúdo central.
- Frequências destinadas ao LFE.
- Preservação da dinâmica sonora.
- Prevenção de clipping e distorções.
- Equilíbrio de volume entre os canais.
- Preservação das características do áudio original.

Não force a geração de efeitos espaciais artificiais excessivos. O resultado deve priorizar naturalidade, inteligibilidade dos diálogos e imersão.

## 4. Formatos de saída

Inicialmente, disponibilize os seguintes formatos, respeitando a compatibilidade com o contêiner de destino:

- Dolby Digital 5.1 — AC-3.
- Dolby Digital Plus 5.1 — E-AC-3.
- AAC 5.1.
- FLAC 5.1.

Avalie a utilização do E-AC-3 como formato padrão.

É importante não confundir Dolby Digital Plus 5.1 com Dolby Atmos. O FFmpeg convencional não gera automaticamente os metadados de objetos sonoros necessários para Dolby Atmos. Portanto, não identifique uma faixa como Atmos simplesmente por utilizar E-AC-3.

## 5. Integração com a interface do Audio Switch

Analise a interface atual e implemente essa funcionalidade dentro do fluxo existente, evitando criar telas desnecessárias ou duplicar configurações.

A funcionalidade deverá permitir:

- Habilitar ou desabilitar o upmix.
- Selecionar individualmente quais faixas de áudio serão convertidas.
- Selecionar o codec de saída.
- Configurar o bitrate, quando aplicável.
- Manter ou não a faixa estéreo original no arquivo final.
- Identificar automaticamente a quantidade de canais das faixas disponíveis.
- Exibir informações sobre o formato original e o formato resultante.

A opção deverá estar disponível para as faixas selecionadas para composição do arquivo final, independentemente da seleção utilizada exclusivamente para diagnóstico e sincronização.

Por exemplo, caso existam duas faixas estéreo, uma em português e outra em inglês, o usuário deverá conseguir converter somente uma delas ou ambas.

A conversão não deve ser obrigatória. Caso esteja desabilitada, o comportamento atual do Audio Switch deverá permanecer inalterado.

## 6. Integração com o processamento existente

Analise cuidadosamente a arquitetura atual do projeto antes de implementar qualquer alteração.

O upmix deverá ser integrado ao fluxo de processamento existente, respeitando:

- Extração de faixas de áudio.
- Diagnóstico e análise de sincronização.
- Correção de offset e demais ajustes temporais.
- Seleção das faixas do arquivo final.
- Processamento em lote.
- Multiplexação de áudio e vídeo.
- Preservação de idiomas, títulos e demais metadados.

Preferencialmente, execute o upmix após os ajustes de sincronização e antes da multiplexação final, desde que essa abordagem seja compatível com a arquitetura existente.

Evite recodificações intermediárias desnecessárias, utilizando uma única etapa de codificação final sempre que possível.

O vídeo não deverá ser recodificado em razão dessa funcionalidade.

## 7. Validações e tratamento de erros

Utilize o FFprobe para identificar e validar as características das faixas de áudio.

Implemente as seguintes validações:

- Confirmar que a faixa de entrada possui dois canais e um layout estéreo compatível.
- Não converter automaticamente faixas que já possuem áudio surround.
- Verificar a disponibilidade do filtro `surround` e dos encoders na instalação do FFmpeg.
- Validar a compatibilidade entre o codec selecionado e o contêiner de saída.
- Confirmar que o resultado possui seis canais e o layout esperado.
- Verificar a duração e a sincronização do áudio resultante.
- Preservar os metadados pertinentes.
- Não sobrescrever os arquivos originais.
- Tratar erros individualmente durante o processamento em lote.
- Não apresentar uma conversão como concluída caso alguma validação obrigatória falhe.

## 8. Desempenho

Como o Audio Switch trabalha com filmes, séries e múltiplos arquivos simultaneamente, a implementação deverá priorizar eficiência.

- Utilizar exclusivamente processamento local.
- Não depender de APIs externas.
- Reutilizar a instalação existente do FFmpeg.
- Evitar novas dependências desnecessárias.
- Controlar o consumo de CPU e memória.
- Reutilizar o sistema existente de filas, progresso, cancelamento e logs, quando disponível.
- Evitar arquivos temporários desnecessários.
- Garantir a limpeza segura dos arquivos temporários após o processamento.

## 9. Arquitetura e expansibilidade

Embora a implementação inicial utilize exclusivamente o FFmpeg, gostaria que a funcionalidade fosse modular, permitindo futuramente adicionar outros algoritmos de upmix, incluindo soluções baseadas em inteligência artificial.

Alguns projetos que poderão servir como referência futura:

- https://github.com/coderynx/spatial-audio-upmixer
- https://github.com/nutuzar/nUpmix
- https://github.com/Thibault-Savenkoff/Spatial-Audio-Upmixer
- https://github.com/final-wav/SurroundUpmix

Não implemente essas dependências neste momento. A prioridade é desenvolver uma solução funcional, leve, gratuita e automatizada utilizando o FFmpeg que já faz parte do projeto.

Evite, entretanto, criar abstrações excessivas que não sejam necessárias para a implementação atual.

## 10. Testes e critérios de aceitação

Realize testes contemplando:

- Conversão de uma faixa estéreo para 5.1.
- Conversão de múltiplas faixas do mesmo arquivo.
- Processamento em lote de múltiplos arquivos.
- Preservação opcional da faixa original.
- Arquivos MKV e MP4.
- Diferentes codecs de entrada e saída.
- Faixas com offsets e ajustes de sincronização.
- Faixas que já possuem áudio multicanal.
- Cancelamento e falhas durante o processamento.
- Regressão das funcionalidades existentes.

Valide também, sempre que possível, o nível de sinal, a ausência de clipping, a distribuição sonora entre os canais e a preservação da duração original.

## 11. Execução da implementação

Antes de iniciar as alterações:

1. Analise completamente a arquitetura atual do Audio Switch.
2. Identifique os componentes que serão afetados.
3. Verifique os recursos disponíveis na versão instalada do FFmpeg.
4. Determine a estratégia de processamento e os parâmetros mais adequados.
5. Implemente a funcionalidade no back-end e no front-end.
6. Execute os testes e corrija eventuais regressões.
7. Apresente um relatório das alterações realizadas, parâmetros utilizados, limitações identificadas e resultados dos testes.

Não quero apenas uma proposta conceitual ou um script isolado. Quero que essa funcionalidade seja efetivamente integrada ao Audio Switch, respeitando os padrões, a arquitetura e os fluxos já estabelecidos no projeto.

O objetivo final é que o usuário consiga selecionar uma faixa estéreo, habilitar a conversão e obter automaticamente um áudio surround 5.1 com qualidade satisfatória, sem precisar realizar configurações complexas de engenharia de áudio.