# Testes e sequência de implementação

## Matriz de hardware

O CI não tem GPU. A rota de hardware é validada em máquinas locais, com evidência arquivada como em [RELEASE](../../RELEASE.md).

| Máquina | Por que entra |
|---|---|
| NVIDIA RTX 30 ou 40 | NVDEC com AV1; NVENC |
| NVIDIA GTX 16 ou RTX 20 | Sem AV1; prova o fallback por capacidade |
| AMD RX 6000 ou 7000 | VCN com AV1; AMF |
| Intel Iris Xe ou Arc | Quick Sync com AV1; `h264_mf` em hardware |
| Intel UHD 630 | iGPU antiga, sem AV1 nem HEVC 4:2:2 |
| Notebook híbrido Intel + NVIDIA | Escolha de adaptador, tomada e bateria, preferência do Windows |
| VM sem GPU | Tudo na CPU, sem erro e sem DLL de driver obrigatória |
| Sessão de área de trabalho remota | Adaptador remoto ou ausente |
| Windows N sem Media Feature Pack | Cadeia do preview sem `h264_mf` |

Cada máquina registra o resultado de `hw-info --json` e `hw-test --json` junto com o ambiente de [benchmarks](../melhorias-possiveis/benchmarks.md).

## Testes

| Tipo | Onde roda | O que cobre |
|---|---|---|
| Unitário de conversão | CI | NV12, P010, Y210 e Y410 para os formatos alvo; versão SIMD contra a escalar; bits baixos do P010 diferentes de zero |
| Unitário de política | CI, com tabelas de capacidade falsas | Elegibilidade, heurística, medição, bateria, sessões ocupadas, quarentena e motivos registrados |
| Cache de capacidades | CI | Invalidação por driver, app e FFmpeg; arquivo corrompido; marcador de sessão órfão |
| Paridade do nível 1 | Matriz | 36 casos de âncoras e 34 CSVs idênticos entre `--hwaccel cpu` e `--hwaccel gpu --require-gpu` |
| Injeção de falhas | Matriz, build de debug | `AS_HW_FAULT=open\|decode@N\|corrupt@N\|device_removed@N\|hang@N\|crash@N` força cada linha da matriz de [07](07-falhas-e-fallback.md) |
| Cancelamento | Matriz | p95 < 2 s com GPU ativa, inclusive com `hang@N` |
| Lote híbrido | Matriz | 100 pares com concorrência 1, 2, 4 e 8; sessões ocupadas caem na CPU; falhas isoladas |
| Preview | Matriz | Fontes do corpus reproduzidas no WebView2; seek a até 1 quadro; cadeia de encoders |
| Equivalência dos níveis 2 e 3 | Matriz | Tolerâncias de [05](05-redimensionamento-e-comparacao.md) |

## Medição

O JSON por rodada de [benchmarks](../melhorias-possiveis/benchmarks.md) ganha, por etapa de vídeo: `backend`, `adapter`, `driver`, `decodedFrames`, `decodeFps`, `transferBytes`, `gpuSessions` e `fallbacks`. Cada caso roda com `--hwaccel cpu` e com `--hwaccel gpu` no mesmo build e na mesma máquina. O modo `auto` é avaliado contra os dois.

Critério do modo `auto`: em nenhum caso fica mais de 5% pior que o melhor dos dois backends no tempo de parede da etapa de cenas.

## Sequência

| Fase | Entrega | Gate |
|---|---|---|
| G0 · Linha de base | NASM no build do FFmpeg, `libdav1d`, temporizadores do MTR-09 e linha de base da entrega S16 | Goldens de paridade idênticos ou diferenças documentadas e aceitas; linha de base medida com a CPU otimizada |
| G1 · Detecção | Módulo `core/src/hw`, enumeração, capacidades, autoteste, cache e `hw-info` | `hw-info` correto em toda a matriz; VM sem GPU sem erro |
| G2 · Nível 1 | `VideoDecoder` em `scene.cpp` e `grab.cpp`, conversão exata, sentinela, `--hwaccel` e `--require-gpu` | Gate de [04](04-decodificacao.md) |
| G3 · Política e falhas | Modo `auto`, heurística, aprendizado, sessões por adaptador, lote híbrido, watchdog, quarentena e proteção contra queda | Injeção de falhas sem job falho; critério do modo `auto` atendido |
| G4 · UI e API | Seção de configurações, diagnóstico, eventos, preferências, `JobConfig` e ABI | Aceite em português e inglês, teclado e janela reduzida; UI e CLI com a mesma configuração efetiva |
| G5 · Preview | Proxies com `scale_d3d11`, NVENC, AMF e `h264_mf`; `playableCodecs` do WebView2 | Gate de [06](06-preview-e-proxies.md) |
| G6 · Nível 2 e QSV | Análise rápida com `scale_d3d11`; QSV opcional, se o `h264_mf` em Intel ficar abaixo do esperado | Gate de equivalência do nível 2 |
| G7 · Nível 3 (condicional) | OpenCV T-API, só se o MTR-09 indicar gargalo em `matchTemplate` | Gate do nível 3 |

G0 é obrigatória antes de G2: sem ela, a comparação entre CPU e GPU fica distorcida. G4 pode avançar em paralelo a G3 com dados falsos de capacidade. G6 e G7 só começam com G3 concluída e medida.
