# Especificação do AudioSwitch

Use este índice como entrada. Cada documento define um domínio, seu contrato e como verificar a implementação. Decisões novas de especificação estão identificadas como defaults de projeto. Quando o resultado do legado depende de detalhes do algoritmo ou do contêiner, os testes de caracterização registram o comportamento antes da migração.

| Documento | Conteúdo |
|---|---|
| [01 · Produto](01-produto.md) | Público, escopo, fluxo e critérios de entrega |
| [02 · Arquitetura](02-arquitetura.md) | Monorepo, dependências, responsabilidades e fronteiras |
| [03 · Pipeline e probe](03-pipeline-e-probe.md) | Fluxo de processamento, mídia, streams e validação |
| [04 · Matching e âncoras](04-matching-e-ancoras.md) | Algoritmos visuais, precedência e revisão |
| [05 · Áudio](05-audio.md) | PCM, cortes, velocidade, silêncio e múltiplas faixas |
| [06 · Legendas](06-legendas.md) | SRT, ASS/SSA, bitmap e regras temporais |
| [07 · Mux e saída](07-mux-e-saida.md) | MKVToolNix, FFmpeg, preservação e publicação |
| [08 · API e CLI](08-api-e-cli.md) | ABI, JSON, eventos e inventário de flags |
| [09 · Fila, lote e recuperação](09-fila-lote-e-recuperacao.md) | Estados, concorrência, checkpoints e colisões |
| [10 · Projetos, banco e cache](10-dados-e-cache.md) | Dados persistidos, migração e política local |
| [11 · Interface](11-interface.md) | Telas, ações, idiomas, acessibilidade e estados |
| [12 · Preview e diagnóstico](12-preview-e-diagnostico.md) | Timeline, edição, proxies, waveform, logs e QC |
| [13 · Build e distribuição](13-build-e-distribuicao.md) | Toolchain, Windows, fontes e verificação de runtime |
| [14 · Testes e paridade](14-testes-e-paridade.md) | Fixtures, comparação e critérios por nível |
| [15 · Sequência de implementação](15-sequencia-de-implementacao.md) | Fases, dependências e gates |
| [16 · Remixagem](16-remixagem.md) | Fundo da faixa boa com a fala da dublagem, aba própria e opção no sync |
| [Aceleração de vídeo por GPU](aceleracao-gpu/README.md) | Decodificação, redimensionamento e comparação no matching, proxies de preview, política automática e fallback |
| [RELEASE](../RELEASE.md) | Artefatos da fase 7 e matriz de aceite em Windows limpo |

## Fontes de verdade

- AVSync.py é a referência de comportamento do motor e da CLI. AVSync_batch.py descreve o pareamento e AVSync_GUI.py ajuda a inventariar os controles do modo profissional.
- [Fontes nativos vendorizados](../NATIVE_SOURCES.md) registra as revisões copiadas.
- [README do monorepo](../../README.md) apresenta o produto, o fluxo e os pacotes de download. O aceite em Windows limpo permanece em [RELEASE.md](../RELEASE.md).

## Convenções

**Legado** descreve comportamento a caracterizar. **Alvo** define o contrato a implementar. **Gate** exige evidência antes de marcar a fase concluída. A documentação usa caminhos relativos para funcionar também em clones do monorepo.
