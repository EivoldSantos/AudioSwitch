# Remixagem de áudio

A remixagem cria uma faixa de áudio nova. Ela junta o **fundo** (música e efeitos) de uma faixa boa com a **fala** de outra faixa que já está na mesma linha do tempo. O caso típico é o `_synced.mkv` que o próprio AudioSwitch gera: o original em 5.1 (`eng`) e a dublagem em estéreo (`por`), vinda de uma fonte pior. A saída é uma faixa como "Português 5.1 (remix)": o fundo do 5.1 original com a fala dublada.

Estado: **alvo**. Nada foi implementado. As escolhas marcadas como *default de projeto* podem mudar. As marcadas como *a fechar por evidência* dependem de medição antes de virar contrato.

## Termos

| Termo | Significado |
|---|---|
| Faixa base | Fornece o fundo. Normalmente é a faixa multicanal de melhor qualidade |
| Faixa de fala | Fornece a fala que entra na saída. Normalmente é a dublagem |
| Fundo | Música e efeitos (M&E) de um canal, depois de retirar a fala |
| Fala | Diálogo isolado de uma faixa |
| Remix | Faixa resultante: fundo da base mais a fala da faixa de fala |

## Entradas

Existe **uma** etapa de motor (`remix`) e três jeitos de chegar nela. Nenhum deles executa o matching visual.

| Entrada | Origem | Regra de alinhamento |
|---|---|---|
| Aba Remixagem, um arquivo | Um contêiner com duas faixas de áudio ou mais | As faixas são tratadas como alinhadas. A verificação abaixo confirma |
| Aba Remixagem, dois arquivos | Arquivo da base e arquivo da fala | Só são aceitos se a diferença de duração for de até 0,5 s (*default de projeto*) e se a verificação passar. Senão, o app bloqueia com `timeline_mismatch` e oferece abrir os dois em Novo trabalho |
| Sync principal | Job de sync com `remixEnabled` | Depois que o sync publica, o app enfileira um job `remix` de um arquivo. A base é a faixa escolhida da referência e a fala é a faixa injetada |

### Verificação de alinhamento

O fundo é o mesmo nas duas faixas, então ele serve de régua. O core faz correlação cruzada da banda baixa (abaixo de 300 Hz, onde há pouca fala) em 8 janelas de 20 s espalhadas pela duração.

- Se o atraso for constante, de até 20 ms, a faixa passa sem aviso.
- Se o atraso for constante e maior que isso, o core propõe corrigir com um deslocamento único, e o usuário confirma.
- Se o atraso variar entre as janelas (deriva ou corte), o core bloqueia com `alignment_suspect` e indica o fluxo de sync.

Os limiares são *default de projeto*. A correlação não usa modelo, então roda antes de qualquer custo de GPU.

## Pipeline

1. **Probe e papéis.** Sugestão automática: base é a faixa com mais canais (no empate, a de maior bitrate). Fala é uma faixa de outro idioma. O usuário pode corrigir. A mesma faixa nos dois papéis gera `same_track`.
2. **Decodificação.** As duas faixas viram PCM float32 a 48 kHz via libswresample. O layout da base é mantido.
3. **Verificação de alinhamento**, como descrito acima.
4. **Separação da base.** No 5.1, o modelo roda no canal FC, onde está quase toda a fala. FL, FR, SL, SR e LFE passam intactos por padrão. A opção `remixSeparateAllChannels` roda o modelo também em FL e FR, para casos com fala fora do centro. Numa base estéreo, o modelo roda em L e R. Resultado: o fundo de cada canal.
5. **Separação da fala.** O modelo roda no canal médio da faixa de fala, `(L+R)/2`, onde a dublagem fica. Resultado: a fala em mono.
6. **Melhoria da fala (opcional).** Ver a seção de melhoria da fala.
7. **Mixagem.** Na base 5.1: `FC = fundo_FC + g·fala`, e os outros canais recebem o próprio fundo. Na base estéreo: `L = fundo_L + 0,707·g·fala`, e o mesmo para R. O ganho `g` é ajustado para a sonoridade da fala nova (BS.1770, medida só nos trechos com voz) ficar igual à da fala retirada da base. O modo manual aceita um ajuste em dB. Depois vem um limitador com teto de −1 dBTP.
8. **Codificação e mux.** Usa os mesmos codecs do upmix: `eac3` 640k (padrão), `ac3`, `aac` e `flac`. A faixa nova entra com idioma (o da faixa de fala, por padrão) e título. **Todas as faixas originais são mantidas.**
9. **Publicação.** Passa pelo `commit.cpp`, com staging, colisão e `overwrite`. O destino padrão é um arquivo novo, `<nome>.remix.mkv`. Substituir o arquivo de entrada exige `overwrite` explícito.

Na primeira versão, o layout da saída é igual ao da base. Para levar uma base estéreo a 5.1, o usuário encadeia o upmix que já existe ([upmix](upmix.md)) depois da remixagem.

## Melhoria da fala

| Opção | Tipo | Comportamento |
|---|---|---|
| `none` | — | Padrão. Fala separada sem outro processamento |
| `denoise` | Modelo preditivo (classe DeepFilterNet / MP-SENet) | Remove ruído e resíduo de fundo. Não cria conteúdo novo |
| `restore` | Modelo generativo (classe Resemble Enhance / VoiceFixer) | Recupera banda e distorção. **Pode inventar timbre ou sílabas.** A UI avisa antes de ativar, e o título da faixa recebe "(restaurada por IA)" |

## Modelos e inferência

- **Runtime:** ONNX Runtime pela API C++, dentro do core. A ordem de execution providers é DirectML (GPU) e depois CPU. O DirectML está em manutenção, então o Windows ML deve ser avaliado como alternativa (*a fechar por evidência*).
- **STFT e iSTFT:** ficam no core, porque os grafos ONNX dos modelos de separação costumam deixá-las de fora. A FFT usa o `av_tx` da libavutil, que já está linkada. Não entra dependência nova para isso.
- **Blocos:** o áudio é processado em blocos de 10 s com 1 s de sobreposição e crossfade linear (*default de projeto*). Isso limita a VRAM e permite cancelar e retomar por bloco.
- **Escolha do modelo de separação** (*a fechar por evidência*). Candidatos: modelos de separação cinematográfica fala/música/efeitos (família Bandit, treinada no Divide and Remaster) e modelos de vocal/instrumental (BS-Roformer, MDX). Critérios, nesta ordem:
  1. A licença dos **pesos** permite redistribuir junto de um produto GPL-2.0-or-later.
  2. O modelo exporta para ONNX e roda no DirectML.
  3. Qualidade nas fixtures desta spec e num teste de escuta com episódios reais.
  4. VRAM máxima e tempo por hora de áudio.
- **Distribuição:** os pesos ficam fora do executável, porque são grandes. Eles vêm num **pacote de modelos** separado, com um `manifest.json` (nome, versão, SHA-256, licença, taxa de entrada, tamanho de bloco). O core confere o hash antes de carregar o modelo. Sem o pacote, a remixagem aparece desabilitada com uma mensagem clara, e o resto do app funciona igual. Não há download automático, para manter o produto offline (*default de projeto*).
- **Link estático** (*a fechar por evidência*). O gate atual (`scripts/check-static-link.ps1`) não aceita DLLs de terceiros. O DirectML costuma vir como `DirectML.dll`. As opções são:
  - ONNX Runtime estático com `DirectML.dll` redistribuída ao lado do executável, como exceção documentada no gate;
  - uma primeira entrega só com CPU, sem DLL extra.

  O suporte entra atrás da opção de build `AUDIOSWITCH_WITH_ONNX`, desligada por padrão até essa decisão.

## Fila, GPU e recuperação

- O job usa `kind: "remix"`. Os estados seguem a [spec 09](09-fila-lote-e-recuperacao.md), sem análise e sem revisão: Enfileirado → Renderizando → Verificando e publicando → Concluído.
- Etapas do Renderizando, com peso próprio no progresso: decodificação, verificação, separação da base, separação da fala, melhoria, mixagem e codificação. Enquanto não houver medição, o percentual é marcado como estimado, como no resto da fila.
- **GPU:** por padrão, só um job de remixagem usa a GPU por vez. Os outros esperam, ou rodam em CPU se o usuário permitir nas Configurações. A remixagem e o matching por GPU dividem o mesmo orçamento da política de `core/src/hw`.
- **Espaço temporário:** o staging guarda os blocos separados em float32. Um fundo 5.1 de 1 h ocupa cerca de 4,1 GB (6 canais × 4 bytes × 48 000 × 3600). O assistente mostra a estimativa e bloqueia com `insufficient_space` antes de começar.
- **Cancelar e retomar:** o cancelamento acontece entre blocos. A retomada recomeça no último bloco verificado, e os blocos gravados no staging são reaproveitados.

## Configuração, ABI e CLI

Campos novos do `JobConfig`, em camelCase como os existentes:

| Campo | Padrão | Uso |
|---|---|---|
| `kind` | `"single"` | Ganha o valor `"remix"` |
| `remixInputs` | — | Lista com um ou dois caminhos |
| `remixBaseTrack` / `remixSpeechTrack` | automático | Arquivo e índice absoluto do stream |
| `remixSeparateAllChannels` | `false` | Roda a separação também em FL/FR |
| `remixSpeechEnhance` | `"none"` | `"none"`, `"denoise"` ou `"restore"` |
| `remixDialogueGainMode` / `remixDialogueGainDb` | `"match"` / `0` | Ganho automático ou manual da fala |
| `remixCodec` / `remixBitrate` | `"eac3"` / `640` | Codificação da faixa nova |
| `remixTitle` / `remixLanguage` | gerado / idioma da fala | Metadados da faixa nova |
| `remixDevice` | `"auto"` | `"auto"`, `"gpu"` ou `"cpu"` |
| `remixEnabled` | `false` | Só no job de sync: enfileira o remix depois da publicação |

- **ABI:** `as_remix_check` faz probe, sugere os papéis e roda a verificação de alinhamento, sem inferência. O job usa o `as_job_enqueue` que já existe, com `kind: "remix"`.
- **CLI:** usa o mesmo envelope JSON (`schemaVersion`, `ok`) e os mesmos códigos de saída da [spec 08](08-api-e-cli.md):

```text
audioswitch-cli remix-check  entrada.mkv [fala.mkv]
audioswitch-cli remix        entrada.mkv [fala.mkv] saida.mkv --base-track N --speech-track M
                             [--enhance none|denoise|restore] [--codec eac3] [--bitrate 640]
                             [--device auto|gpu|cpu]
```

## Interface

- **Nova entrada na sidebar: Remixagem.** O assistente tem quatro passos:
  1. **Arquivos.** Uma área de drop que aceita um ou dois arquivos, ou uma pasta para o lote.
  2. **Faixas.** Tabela com idioma, codec, canais e bitrate, e um seletor de papel (base ou fala) em cada linha. Mostra o resultado da verificação de alinhamento.
  3. **Opções.** Melhoria da fala, destino, codec e bitrate, título e idioma. No modo profissional: ganho manual, separar todos os canais e dispositivo.
  4. **Revisão.** Mostra o tempo estimado, o espaço temporário, se vai usar GPU ou CPU, e o botão Enfileirar.
- **Lote:** numa pasta, entram os arquivos com duas faixas de áudio ou mais. Os papéis são aplicados pela mesma regra de idioma e canais em todos os arquivos. Os arquivos em que a regra não acha o par são listados à parte.
- **Opção no sync:** um checkbox em *Saída e opções*, "Criar remix (fundo do original + dublagem)". Ele só aparece quando a referência tem uma faixa multicanal e há uma faixa injetada. Vem desligado, e um aviso explica que roda depois, como um job separado.
- **Prévia (opcional):** o usuário pode processar um trecho de 30 s antes do job inteiro e comparar a dublagem original com o remix no player.

## Erros

| Código | Quando |
|---|---|
| `timeline_mismatch` | Dois arquivos com durações incompatíveis |
| `alignment_suspect` | Atraso variável entre as janelas da verificação |
| `same_track` / `no_audio_pair` | Papéis inválidos ou menos de duas faixas de áudio |
| `model_missing` / `model_hash_mismatch` | Pacote de modelos ausente ou adulterado |
| `inference_failed` | Falha do modelo. Informa a etapa e o bloco |
| `gpu_unavailable` | GPU recusada. Vai para CPU se `remixDevice` for `auto`, senão falha |
| `insufficient_space` | Staging sem espaço para a estimativa |
| `clipping` | Pico real acima de −1 dBTP depois do limitador |
| `incompatible_container` | Codec escolhido não cabe no contêiner de saída |

## Testes e gate

**Fixtures sintéticas**, com as partes conhecidas: fala com licença livre (por exemplo LibriSpeech, CC BY 4.0), música e efeitos mixados num 5.1 "eng" e num estéreo "por" em AAC 96k. Como as partes verdadeiras são conhecidas, dá para medir:

- a qualidade do fundo (SI-SDR contra o fundo verdadeiro);
- o resíduo de fala em inglês na saída;
- a inteligibilidade da dublagem (STOI contra a fala "por" verdadeira).

Episódios reais servem para o teste de escuta e não entram no repositório.

O gate fecha quando:

- Os modos de um arquivo, de dois arquivos e encadeado ao sync adicionam a faixa e mantêm as originais. Os payloads dos outros streams têm o mesmo hash da entrada.
- A duração da faixa nova fica a até 5 ms da base.
- O resíduo de fala em inglês e a qualidade do fundo ficam dentro dos limiares, que serão definidos com a primeira medição (*a fechar por evidência*).
- Nenhuma saída passa de −1 dBTP.
- O cancelamento na separação leva menos de 2 s em p95, e a retomada recomeça no bloco certo.
- O caminho em CPU conclui numa máquina sem GPU compatível.
- Sem o pacote de modelos, o app funciona como antes e a remixagem aparece desabilitada.
- A licença dos pesos aparece no inventário da tela Licenças.

## Sequência interna

| Passo | Entrega |
|---|---|
| 8a | Decodificação, verificação de alinhamento, mixagem, ganho, codificação e mux, usando as partes verdadeiras das fixtures no lugar do modelo |
| 8b | ONNX Runtime, STFT/iSTFT com `av_tx`, blocos e um modelo de separação em CPU |
| 8c | DirectML, política de GPU, checkpoint por bloco e decisão do link estático |
| 8d | Aba Remixagem e lote |
| 8e | Opção no sync principal |
| 8f | Melhoria da fala (`denoise`, depois `restore`) |

## Fora do escopo

Dolby Atmos e objetos de áudio, upmix do fundo dentro da remixagem (usa-se o upmix existente), tradução ou síntese de voz, e treino de modelos.
