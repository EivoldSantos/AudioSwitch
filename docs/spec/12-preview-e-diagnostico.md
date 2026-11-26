# Preview, edição de âncoras e diagnóstico

## Timeline e reprodução

A linha principal representa o tempo do vídeo de referência. A alternância troca vídeo, áudio e legenda visíveis preservando o playhead, com mapeamento para tempo estrangeiro quando necessário. Em trechos sem correspondência, mostre ausência de preview daquele lado. Seek atualiza todas as trilhas da timeline e exibe o tempo da outra edição quando houver mapeamento.

O core usa FFmpeg para decodificar e gerar proxies temporários com formatos de renderização validados para o ambiente Tauri. Arquivos de preview pertencem a um job e revisão específicos. A UI recebe disponibilidade, erro e duração por eventos; resultados obsoletos não substituem a revisão atual. O player permanece integrado. Não invoque um player externo nem presuma que o WebView consegue abrir os contêineres e codecs de origem.

## Trilhas e controles

| Trilha | Informação | Interação |
|---|---|---|
| Âncoras | Origem, timestamp, score e estado | Selecionar ponto, buscar frame, editar e desfazer último ajuste de rascunho |
| Segmentos | Limites, duração, mudança de taxa e trechos sem mapa | Navegar e inspecionar detalhes |
| Waveform | Faixa atualmente selecionada e escala temporal | Alternar referência e sincronizado no mesmo eixo |
| Avisos | Frames rejeitados, falhas de alinhamento ou perda de preservação | Abrir detalhe e relacionar a região do vídeo |

## Edição e revisão

1. Selecione um ponto na timeline ou tabela para preencher tempos e miniaturas.
2. Adicione, edite ou exclua em rascunho e valide limites e ordem. Timeout/cancelamento preserva a última revisão válida.
3. Recalcule segmentos. Proxies, waveform sincronizada e QC afetados ficam pendentes até reconstrução.
4. Aprove e enfileire o render a partir do snapshot revisado. Toggle de revisão automática permite fluxo totalmente automático.

## Logs, relatórios e QC

Exiba timestamps, severidade e estágios. Filtre avisos sem apagar logs do arquivo. Relacione âncoras aos pares de frames quando disponíveis e apresente “sem imagem disponível” quando faltar evidência. Registre referência temporal, revisão, parâmetros, ajustes de áudio, contêiner, artefatos publicados e itens descartados. CSV legado conserva campos que a automação usa. O exportado de diagnóstico contém caminhos apenas no escopo indicado ao usuário.

Aceite alternando as mídias no mesmo playhead, buscando em trecho sem mapa, editando durante geração de proxy e exportando logs/QC após cache hit.
