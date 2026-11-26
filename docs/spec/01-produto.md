# Produto e escopo

O AudioSwitch sincroniza faixas de áudio e legendas de uma edição do vídeo à linha do tempo de outra edição. A referência determina a imagem final. A versão estrangeira fornece as novas faixas. A entrada e a saída ficam no computador do usuário.

## Públicos e modos

| Perfil | Fluxo principal |
|---|---|
| Usuário ocasional | Escolhe os arquivos, confirma as faixas e o destino, revisa avisos e acompanha a fila |
| Usuário técnico | Controla algoritmo, streams e saída, edita âncoras e compara mídia antes da publicação |
| Automação | Usa a CLI nativa em modo não interativo, consome status e conserva os três argumentos posicionais do AVSync |

O seletor simples/profissional é global. A troca de modo conserva todos os valores e indica quando opções avançadas estão ativas. O cálculo depende da configuração do job, independentemente do modo visual.

## Fluxos que compõem a primeira versão

1. Inspecionar referência e estrangeiro, selecionar faixas por indicação de idioma ou índice e validar o contêiner de destino.
2. Rodar sincronização automática. Receber diagnóstico e revisar ou editar âncoras antes de publicar, quando a revisão estiver habilitada.
3. Criar um lote por diretórios, corrigir pares sugeridos e acompanhar itens independentemente.
4. Gerar MKV com as faixas originais e novas faixas sincronizadas. Exportar WAV, legendas, CSV, imagens QC ou logs quando solicitado.
5. Salvar um projeto portável e recuperar um job interrompido após confirmação.

## Limites

- Windows x64 é a plataforma inicial. O app é offline, com instalador e versão portátil.
- MKV tem prioridade. Os demais contêineres entram conforme capacidades e fixtures do fallback existente no AVSync.
- O runtime de mídia é integrado ao executável. O Windows e o WebView2 fazem parte da plataforma do desktop.
- Reescrita de codecs, GUI completa do MKVToolNix, serviços remotos, login e sincronização em nuvem ficam fora do escopo.

## Aceite do produto

Uma pessoa consegue instalar offline, abrir mídias locais, sincronizar e validar a saída em um Windows limpo. Um script existente consegue migrar os comandos AVSync cobertos pela [compatibilidade CLI](08-api-e-cli.md). A [matriz de testes](14-testes-e-paridade.md) define o que precisa ser demonstrado.
