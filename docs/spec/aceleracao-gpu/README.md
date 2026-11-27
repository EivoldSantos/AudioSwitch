# Aceleração de vídeo por GPU

Esta pasta especifica o uso da placa de vídeo nas etapas do AudioSwitch que trabalham com **vídeo**: o matching visual (decodificação, redimensionamento e comparação de quadros) e a geração de proxies de preview. Áudio, upmix, legendas, mux e publicação continuam na CPU e não são alterados por esta especificação.

O usuário final não precisa configurar nada. O core detecta as GPUs, testa o que cada uma decodifica, escolhe sozinho entre GPU e CPU e volta para a CPU quando algo falha. A tela de configurações expõe o controle manual para quem quiser.

## Princípios

1. **Mesmo resultado por padrão.** No modo padrão, a GPU só muda o tempo de execução. Âncoras, scores, segmentos e arquivo final são idênticos aos da CPU. Rotas que alteram números (níveis 2 e 3) só ficam automáticas depois de passar no gate de equivalência.
2. **Automático por padrão.** O modo inicial é `auto`. Nenhuma pergunta no primeiro uso e nenhum passo extra no assistente.
3. **CPU sempre disponível.** Toda rota GPU tem fallback para a rota de CPU atual. Ausência de GPU, driver antigo, área de trabalho remota ou VM não impedem nenhum job.
4. **Fallback explicado, sem alarme.** Quando o core escolhe a CPU ou volta para ela, o motivo aparece no diagnóstico do job. A UI só interrompe o usuário quando ele forçou a GPU e ela não pôde ser usada.
5. **Ganho medido.** Nenhuma escolha automática ou meta de desempenho é declarada sem medição pelo protocolo de [benchmarks](../melhorias-possiveis/benchmarks.md).

## Níveis de aceleração do matching

| Nível | O que vai para a GPU | Efeito no resultado | Padrão |
|---|---|---|---|
| 1 · Decodificação | Decodificação de H.264, HEVC, AV1, VP9 e outros via D3D11VA. O quadro volta para a RAM em resolução cheia | Idêntico bit a bit à CPU | Automático |
| 2 · Redimensionamento | Redução para a resolução de análise com `scale_d3d11` antes da cópia para a RAM | Muda o score de cena e pode mudar candidatos e âncoras | Desligado até passar no gate de equivalência |
| 3 · Comparação | `matchTemplate` e pHash em GPU pelo OpenCV (OpenCL T-API; CUDA só se a medição justificar) | Diferenças de ponto flutuante no score | Desligado; só implementado se a medição apontar gargalo |

## Documentos

| Documento | Conteúdo |
|---|---|
| [01 · Escopo e ganhos](01-escopo-e-ganhos.md) | Onde a GPU entra, onde não entra e o custo real de cada etapa de vídeo |
| [02 · Detecção e capacidades](02-deteccao-e-capacidades.md) | Enumeração de adaptadores, capacidades por codec, autoteste e cache |
| [03 · Política automática](03-politica-automatica.md) | Escolha entre GPU e CPU, aprendizado por medição, lote híbrido, notebook e energia |
| [04 · Nível 1: decodificação](04-decodificacao.md) | Integração em `scene.cpp` e `grab.cpp`, transferência e paridade bit a bit |
| [05 · Níveis 2 e 3: redimensionamento e comparação](05-redimensionamento-e-comparacao.md) | `scale_d3d11`, análise rápida, OpenCV OpenCL/CUDA e gates de equivalência |
| [06 · Preview e proxies](06-preview-e-proxies.md) | Proxy H.264 por encoder de hardware para fontes que o WebView2 não abre |
| [07 · Falhas e fallback](07-falhas-e-fallback.md) | Matriz de falhas, watchdog, dispositivo removido, quarentena e cancelamento |
| [08 · Interface, API e dados](08-interface-api-e-dados.md) | Configurações, diagnóstico, DTOs, ABI, CLI, eventos e persistência |
| [09 · Build e distribuição](09-build-e-distribuicao.md) | Flags do FFmpeg e do OpenCV, dependências, licenças e DLLs de driver |
| [10 · Testes e sequência](10-testes-e-sequencia.md) | Matriz de hardware, gates e fases G0 a G7 |

## Decisões de projeto

| Tema | Decisão |
|---|---|
| API de decodificação | D3D11VA via `hwaccel` do libavcodec. Funciona em NVIDIA, AMD e Intel sem dependência extra e usa o mesmo hardware que NVDEC, VCN e Quick Sync. NVDEC/CUDA, QSV e D3D12VA ficam como alternativas, adotadas só se a medição mostrar ganho |
| Redimensionamento | `scale_d3d11`, que mantém o quadro na superfície D3D11 do decoder. `scale_cuda` só entra se a rota CUDA for adotada |
| Comparação de quadros | OpenCV T-API (OpenCL), que roda nas três marcas. `cv::cuda::TemplateMatching` exige OpenCV com CUDA, só funciona em NVIDIA e aumenta muito a distribuição |
| Encoders do preview | NVENC, AMF e QSV quando a GPU correspondente existir; Media Foundation (`h264_mf`) como rota universal do Windows |
| Paridade | Quadros do nível 1 são convertidos para o formato de pixel da decodificação por software antes do grafo de filtros e comparados no autoteste |
| Modo padrão | `auto`, com escolha por codec, profundidade de bits e resolução, baseada em capacidade e em medição |
| Escopo de áudio | Nenhuma alteração. Decodificação, sincronização, upmix e codificação de áudio permanecem na CPU |

## Relação com a especificação existente

- [02 · Arquitetura](../02-arquitetura.md): contextos de hardware pertencem ao job ou à sessão de preview, como os contextos de FFmpeg e OpenCV.
- [04 · Matching e âncoras](../04-matching-e-ancoras.md): o resultado continua reproduzível; o backend usado entra no registro do job e, nos níveis 2 e 3, na chave de cache.
- [09 · Fila e lote](../09-fila-lote-e-recuperacao.md): sessões de GPU entram no orçamento de concorrência.
- [12 · Preview](../12-preview-e-diagnostico.md): os proxies passam a cobrir fontes HEVC, AV1, VP9 e outras que hoje recebem `unsupported_preview`.
- [13 · Build](../13-build-e-distribuicao.md): DLLs de driver da GPU são exceções legítimas de plataforma no gate de release.
- [Auditoria do motor](../melhorias-possiveis/auditoria-motor.md): MTR-09 (tempo por subetapa do matching) é a medição que decide os níveis 2 e 3.
