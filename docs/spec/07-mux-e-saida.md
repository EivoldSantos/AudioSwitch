# Mux, metadados e publicação

## Roteamento

MKV, MKA e MKS usam a integração Matroska quando compatível. Outros contêineres usam as APIs de libavformat. Qualquer rota alternativa deve relatar perda de preservação detectada antes de publicar. O fluxo copia os streams originais compatíveis e adiciona faixas sincronizadas de áudio e legenda com tags de idioma.

## Matroska dentro do processo

1. Inventarie caminhos de `mkvmerge` usados no AVSync e as dependências transitivas do código, incluindo libEBML, libMatroska e fmt. Traduza opções em configuração tipada.
2. Identifique globals mutáveis, logging e chamadas de saída fatal. Converta o caminho integrado para erro recuperável e teardown por job. Prove que uma falha não encerra o app nem contamina o próximo mux.
3. Use uma seção serializada para o mux Matroska enquanto o componente não tiver passado no teste de reentrância. O restante da fila pode processar em paralelo.
4. Preserve capítulos, anexos, fontes, idiomas, ordem, nomes e flags das faixas quando aplicáveis. Use inspeção do arquivo e hashes de payload para validar anexos. Registre o comportamento de UIDs e tags que apontam para faixas.
5. Implemente limpeza de nomes como parte da gravação nova onde equivalente. Caracterize quais streams cada caminho legado de `mkvpropedit` e FFmpeg limpa antes de congelar a regra. A edição tem como alvo a saída do job.

## Commit da saída

Escreva temporário no mesmo volume do destino. Termine e reabra o contêiner. Confira streams esperados, timestamps e metadados críticos. Publique com rename/substituição adequada ao Windows e verifique novamente colisão na hora do commit. Havendo um destino existente, o padrão UI é pedir autorização ou escolher outro nome. O lote pula existentes no modo legado por padrão. Falha de disco, destino ocupado ou cancelamento conserva a saída anteriormente publicada.

Exporte WAV, CSV, QC, áudio extraído e legendas conforme solicitado. Identifique faixas adicionadas de forma explícita em vez de inferir só pelo último índice quando isso for ambíguo. `--delete_output_after_extract` exige seleção explícita e extrações integralmente verificadas. A mídia de entrada fica preservada.

## Gate

Muxar duas vezes no mesmo processo, provocar falha no meio de um job e muxar de novo. Verificar quantidade e ordem de faixas, capítulos, fontes/anexos, defaults, forced e títulos. Testar substituição autorizada e sem autorização, extração parcial, contêiner incompatível e destino bloqueado.
