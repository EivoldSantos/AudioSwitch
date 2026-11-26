# Estratégia de testes e paridade

Use AVSync Python com versões fixadas de mídia e bibliotecas como oráculo de caracterização. O alvo é equivalência semântica. Hash igual é apropriado para payload idêntico como um anexo copiado. Contêineres podem variar em metadados gerados e ordem de estruturas internas sem alterar o comportamento contratado.

## Níveis

| Nível | Abrangência |
|---|---|
| Unitário | Timecode, flags, pHash, limites e arredondamento, ajustes de áudio, SRT/ASS, chave de cache |
| Contrato | JSON, C ABI, ownership, estados e eventos, códigos da CLI, validação no Rust |
| Integração | Pipeline por fixture, processamento concorrente, reentrada no mux, recuperação e publicação |
| Desktop | Assistente, modo profissional, revisão, zoom/seek, teclado, exportação e tratamento de erros |
| Distribuição | Windows limpo x64, offline, ausência de ferramentas de processamento externas |

## Matriz mínima

| Fixture | Invariante a conferir |
|---|---|
| WAV de 1 segundo em caminho Unicode e arquivo inválido | Probe, duração, stream, código de saída e erro |
| Edições com offset, drift e cortes | Âncoras, segmentos, decisão de matching e medições em pontos definidos |
| Planos estáticos, escuros e recortes de aspecto | Qualidade, deduplicação e estabilidade dos candidatos |
| Faixas múltiplas e silêncio | Seleção, duração, recorte, padding, idiomas e sample rate |
| SRT e ASS, eventos na borda, PGS/VobSub | Texto e estilo preservados, tempos transformados ou preservados conforme a rota |
| MKV com capítulos, fontes, anexos, títulos e flags | Quantidade e ordem, idiomas, flags e bytes de anexo |
| Contêiner não MKV e codec incompatível | Rota de fallback, avisos e rejeição antes de publicar |
| Lote com nomes repetidos e saída existente | Revisão manual, regra de skip, repetição e sem sobrescrita involuntária |
| Falha, cancelamento e fechamento forçado | Destino íntegro, checkpoint utilizável e fila restante |

## Evidência comparável

Grave entrada e versão do oráculo, opções normalizadas, scores, âncoras, segmentos, duração e inventário de streams/chapters/anexos. Use timestamps exatos quando o formato permitir. Para comparação numérica derivada de decodificação, registre tolerâncias por fixture em amostras, frames ou timebase. Calibre a tolerância contra o baseline antes de aceitar resultado novo; nenhuma diferença de decisão deve ser ocultada por tolerância genérica.

O harness da fase 1 está em `tests/characterization` e os snapshots em `tests/golden`. A comparação usa `--check` com tolerância de 1e-3 em floats e normaliza só tempos de execução, endereços, caminhos e mensagens localizadas do sistema. Decisões (âncoras, segmentos, faixas, streams) são comparadas exatamente. `tests/golden/ACHADOS.md` lista o que o legado faz, incluindo os bugs conhecidos.

Desvios aceitos precisam ter motivo e teste. Bugs conhecidos do legado, como frames QC ausentes com cache hit, são tratados como diferenças deliberadas e têm teste próprio. Registre o ambiente usado e não conte testes escritos ou ainda rodando como aprovados.
