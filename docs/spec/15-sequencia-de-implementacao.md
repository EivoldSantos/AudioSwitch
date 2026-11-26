# Sequência de implementação e gates

| Fase | Entrega | Gate para avançar |
|---|---|---|
| 0 · Base | Inspeção nativa, CLI, desktop e build comum | Execute probe com arquivo válido e inválido, valide link estático e Windows limpo |
| 1 · Caracterização | Fixtures, snapshots e inventário de flags | Rode o Python e registre baseline reproduzível, incluindo casos sem MKVToolNix |
| 2 · Temporal | Matching OpenCV, âncoras manuais, segmentos | Mostre equivalência de decisões no baseline e correção por edição manual |
| 3 · Faixas | Áudio iterativo, SRT/ASS e passthrough bitmap | Arquivos separados têm duração, mapeamento, idiomas e formatos corretos |
| 4 · Saída | Matroska integrado, fallback, metadados e exportações | Prove preservação, falha recuperável em processo e commit seguro |
| 5 · Jobs | C ABI de jobs, CLI compatível, batch, SQLite e cache | Windows local processa lote, reinicia e recupera sem perder saída |
| 6 · Desktop | Modo simples/pro, player, editor, fila e diagnóstico | Valide dois idiomas e fluxos completos com teclado e mouse |
| 7 · Release | Portátil e instalador offline, licença e CI | Execute a matriz em Windows limpo e arquive a evidência |

## Decisões a fechar por evidência

- **FFmpeg:** matriz de codecs/contêineres liberados e configuração real das libs após migrar filtros e mux. Evidência na fase 3 ou 4.
- **Matroska:** dependências mínimas, como remover saída fatal e quais caminhos são reentrantes. Se os testes falharem, mantenha a execução Matroska serializada e corrija a integração antes do release.
- **Paridade:** comportamento de intervalos uniformes, seleção automática e limiares nas bordas; registre a saída observada antes de migrar.
- **Preview:** codec/contêiner de proxy, papel do WebView2 e orçamento de disco, validados no mesmo Windows alvo.
- **Portátil:** aceite em Windows com WebView2 disponível. Para uma máquina sem WebView2, documente o instalador offline como caminho suportado.

## Estado de referência

A fase 0 tem código de probe, frontend de inspeção, scripts de build/smoke test e workflow Windows. O frontend e a checagem de compilação do C++ passaram na verificação anterior. O link completo, o smoke test executado e o instalador não foram confirmados. As fases seguintes são requisitos planejados.
