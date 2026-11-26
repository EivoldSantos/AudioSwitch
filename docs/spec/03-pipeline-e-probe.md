# Pipeline, ingestão e descoberta de mídia

## Fluxo

| Estágio | Entrada | Resultado observável |
|---|---|---|
| Preparação | Rascunho, caminhos, preferências e destino | Configuração validada e congelada |
| Probe | Arquivos de referência, estrangeiro e associados | Streams, formato, duração e avisos |
| Matching | Vídeos, configuração visual e cache | Âncoras candidatas e evidências |
| Segmentação | Âncoras aceitas e limites de áudio | Mapa temporal e segmentos |
| Revisão | Diagnóstico e alterações do usuário | Revisão aprovada ou devolvida ao cálculo |
| Render | Segmentos e streams selecionados | Novas faixas de áudio e legendas |
| Mux e verificação | Referência, faixas e configurações | Contêiner temporário verificado |
| Publicação | Saída verificada e artefatos solicitados | Arquivos finais e resumo do job |

Para automação não interativa, o job usa a configuração efetiva e a política de revisão explicitada pelo comando. Em UI, editar âncoras após a análise invalida segmentos, preview sincronizado e render daquela revisão.

## Probe

- Use caminhos UTF-8 na fronteira e a representação Unicode nativa no Windows. Teste caminhos com acentos, espaços e arquivos ausentes. Valide que a entrada é arquivo local regular antes de abrir.
- Preserve índice absoluto, tipo, codec, idioma, nome, flags, duração, canais, taxa de áudio e dimensões quando conhecidos. Diferencie valor ausente de zero para os novos campos.
- Amplie o probe inicial com bases de tempo, timestamps de início, capítulos, idiomas e anexos quando os consumidores precisarem desses dados.
- Exponha identificador estável por stream dentro de um snapshot. Se o arquivo mudar e a correspondência tornar-se ambígua, solicite seleção ou falhe no modo não interativo.

## Seleção

Índice absoluto explícito tem prioridade sobre idioma e precisa apontar para stream do tipo correto. Modo interativo resolve ambiguidade na UI ou no terminal. Modo automático reproduz a política de fallback do legado caracterizada por fixtures. A seleção estrangeira aceita primária, todas ou índices explícitos e resolve idioma de cada faixa.

## Validações

- Verifique destino, contêiner, codecs solicitados, acesso ao diretório e aliases entre fonte e saída. Valide espaço livre novamente antes do mux.
- Se faltar vídeo necessário para o matching, explique a escolha necessária. Suporte de áudio avulso requer mapeamento manual utilizável e validação explícita do caminho de processamento.
- Um probe legível com duração desconhecida pode inspecionar a mídia. Um estágio que depende de duração deve derivá-la com regra documentada ou parar com erro acionável.

Referência de migração no AVSync.py. Funções `get_stream_info`, `find_audio_stream_index_by_lang`, `resolve_track_languages` e `parse_foreign_tracks_arg`.
