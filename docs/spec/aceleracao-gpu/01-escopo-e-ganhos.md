# Escopo e ganhos esperados

## Etapas e decisão

| Etapa | Onde roda hoje | Com esta especificação | Motivo |
|---|---|---|---|
| Probe | CPU (`probe`) | CPU | Só lê cabeçalhos |
| Chave do cache | CPU, leitura integral (MTR-02) | CPU | Limitada por disco; corrigida pela entrega própria |
| Extração e sincronização de áudio | CPU (`audio.cpp`) | CPU | Fora do escopo: volume de dados pequeno e sem ganho em GPU |
| Upmix e codificação de áudio | CPU (filtro `surround`, encoders AAC/AC-3/E-AC-3/FLAC) | CPU | Fora do escopo: o FFmpeg não tem encoders de áudio em GPU |
| Legendas | CPU | CPU | Fora do escopo |
| **Cenas: decodificação** | CPU, `thread_count = 0` (`scene.cpp:136`) | **GPU no nível 1** | Decodifica todos os quadros dos dois vídeos; é o candidato principal |
| **Cenas: score de mudança** | CPU, `select(scene)` em resolução cheia | CPU no nível 1; GPU reduzida no nível 2 | Ver "Custo da cópia" |
| **Cenas: cinza, redução, pHash, PNG** | CPU (`scene.cpp:299-320`, `visual.cpp`) | CPU; pHash pode ir ao nível 3 | Só para quadros selecionados |
| **Amostragem uniforme** | CPU com seek (`grab.cpp`) | GPU no nível 1 quando a política indicar | Seeks curtos amortizam pouco a abertura da sessão de hardware |
| **Comparação (`matchTemplate`)** | CPU, OpenCV sem OpenCL | CPU; GPU no nível 3 | Imagens de 640×360; ganho incerto |
| **Proxy de preview** | Remux só de H.264, MPEG-4 e MJPEG (`mux.cpp:1424`) | **Decodificação e codificação em GPU** | Hoje HEVC, AV1 e VP9 ficam sem preview |
| Mux e publicação | CPU, libavformat | CPU | Limitado por disco; o vídeo não é recodificado |

## Custo da cópia GPU → RAM

No código atual, o grafo é `buffer → select(scene) → format`. O `select` compara cada quadro com o anterior **na resolução de origem**, e só os quadros selecionados são convertidos para RGB e reduzidos para 640×360. Consequências:

- No nível 1, todo quadro decodificado volta para a RAM em resolução cheia. Um quadro 4K NV12 tem ≈ 12,4 MB; a 24 fps são ≈ 300 MB/s, folgado para PCIe 3.0 x16 e para iGPU com memória compartilhada. O custo existe, mas é muito menor que decodificar HEVC 4K em software.
- Reduzir na GPU antes da cópia (nível 2) só economiza essa transferência se o score de cena também for calculado no quadro reduzido. Isso muda o score e, portanto, os candidatos. Por isso o nível 2 é uma rota de **análise rápida** com gate de equivalência, não uma otimização transparente.

## Pré-requisito da linha de base

O FFmpeg vendorizado é configurado com `--disable-x86asm` (`scripts/build-ffmpeg.sh:18`). Sem assembly, os decoders H.264/HEVC e o `swscale` usam os caminhos em C, várias vezes mais lentos que os caminhos SIMD. Comparar GPU com essa CPU superestima o ganho da GPU e deixa o fallback lento.

Default de projeto: a fase G0 habilita NASM no build e refaz os goldens de paridade antes de qualquer medição de GPU. Decoders produzem a mesma saída com ou sem assembly; o `swscale` pode arredondar diferente e precisa da verificação de paridade visual (`visual_parity.py`). O oráculo (gyan full) usa assembly, então a mudança tende a aproximar a paridade.

## Ganhos esperados

Hipóteses para priorizar a medição, não resultados:

| Caso | Expectativa | Por quê |
|---|---|---|
| HEVC 10 bits 1080p/4K | Maior ganho do nível 1 | Decodificação por software é a mais cara do corpus |
| AV1 | Grande ganho onde houver suporte (RTX 30+, RX 6000+, Arc, Intel 11ª geração+) | Decoder de software caro |
| H.264 8 bits até 1080p em CPU de 8+ núcleos | Ganho pequeno ou nulo em job único | A CPU já decodifica muitas vezes acima do tempo real |
| Lote com concorrência > 1 | Ganho de vazão | A GPU libera núcleos para os jobs que estão na CPU |
| Preview de fonte HEVC/AV1 | Funcionalidade nova | Hoje o preview falha com `unsupported_preview` |

Meta de aceitação: nenhum caso piora mais de 5% em tempo de parede no modo `auto`, e os casos com ganho apontam para os JSONs de medição.
