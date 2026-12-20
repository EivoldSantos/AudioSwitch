# Interface desktop

Tauri hospeda React/TypeScript e componentes shadcn/ui. Fundo preto, superfícies escuras e roxo para ações primárias, foco e seleção. Cores de aviso e erro têm texto ou ícones associados. Use uma sidebar persistente no desktop e mantenha acesso aos destinos ao reduzir a janela.

## Navegação

| Tela | Conteúdo principal | Ação primária |
|---|---|---|
| Novo trabalho | Assistente, escolha de arquivos e destinos | Analisar ou enfileirar |
| Remixagem | Arquivo(s) já alinhados, papéis base/fala, opções da remixagem ([spec 16](16-remixagem.md)) | Enfileirar remix |
| Fila | Jobs ativos e pendentes, progresso, erros e ordem | Abrir job ou controlar processamento |
| Projetos | Projetos recentes e caminhos ausentes | Abrir, criar ou importar |
| Histórico | Tentativas, resultado e artefatos | Abrir diagnóstico ou repetir |
| Diagnóstico | Timeline, player, âncoras, qualidade, segmentos, QC e logs | Aprovar revisão ou recalcular |
| Configurações | Idioma, modo, concorrência, retenção e caminhos locais | Salvar preferências |
| Licenças | Avisos, versões e componentes | Consultar código e licenças |

## Assistente

1. **Arquivos.** Cada destino de drop indica função: referência, estrangeiro e legenda opcional. Múltiplos arquivos de vídeo sem papel definido exigem confirmação de associação. Um drop não inicia análise de sincronismo automaticamente; permite probe para preencher os próximos passos.
2. **Faixas.** Exiba idioma, codec, índice, nome, canais e flags quando presentes. Mostre indicação da seleção automática e permita corrigir. Quando idioma faltar, exponha escolha da tag antes de continuar.
3. **Saída e opções.** Caminho sugerido e editável, MKV priorizado, opções de exportação e aviso de colisão. Modo simples exibe escolhas essenciais. Modo profissional organiza matching, uniforme, áudio, legenda, mux, cache e recursos. O checkbox "Criar remix" fica aqui, desligado por padrão ([spec 16](16-remixagem.md)).
4. **Revisão.** Mostre entradas, destino, faixas, ações de sobrescrita e avisos elimináveis. Foco no primeiro erro quando uma etapa não puder avançar. Depois de enfileirar, abra o job ou retorne à fila.

## Fila e feedback

- Dê status por item, estágio, progresso determinado ou indeterminado e motivo do erro. Destaque jobs aguardando revisão ou confirmação de retomada.
- Mostre ações por estado: pausar ativo em checkpoint, cancelar, retomar, repetir falha, reordenar pendente. Reordenação por teclado deve estar disponível junto ao arrastar.
- Evite roubar foco a cada evento de progresso. Use regiões de anúncio para mudanças significativas, reconexão e falhas.
- Abra diretório e artefatos somente mediante ação clara. Mostre preview indisponível, arquivo removido, baixo espaço e incompatibilidade de codec com recuperação sugerida.

## Preferências, conteúdo e acessibilidade

Escolha Português ou English no primeiro uso. Salve localmente e permita troca na tela de configurações. Traduza navegação, ações, erros e status. Preserve nomes reais de arquivo e codecs. Use formato local para números e timecodes onde a precisão permanecer clara.

Mantenha atalhos e foco em controles, leitura da tabela de faixas e equivalência de mouse/teclado. A timeline tem uma representação tabular acessível. Evite mensagens que dependam apenas de cor. Preserve rascunho ao alternar para modo profissional e ao voltar do diagnóstico.

Aceite visual e funcional em português e inglês com caminhos longos, janela reduzida, teclado, contraste, arquivo malformado, fila vazia e recuperação de item interrompido.
