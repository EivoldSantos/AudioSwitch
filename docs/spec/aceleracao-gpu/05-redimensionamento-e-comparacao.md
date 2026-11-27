# Níveis 2 e 3: redimensionamento e comparação na GPU

Os dois níveis reduzem o trabalho da CPU e o volume copiado da GPU, mas mudam números que entram nas decisões do matching. Por isso eles têm opção própria, versão de algoritmo própria e gate de equivalência antes de qualquer uso automático.

## Nível 2: redimensionamento (análise rápida)

### O que muda

No pipeline atual, o score de cena, o cinza, o pHash e o tamanho do PNG são calculados no quadro em resolução de origem. A redução para 640×360 (`INTER_AREA`) só acontece depois. No nível 2:

1. A superfície D3D11 do decoder passa por `scale_d3d11` na própria GPU, até a **resolução de análise**: altura 540 com aspecto preservado (960×540 para 16:9).
2. Só o quadro reduzido é copiado para a RAM: ≈ 0,78 MB em NV12 contra ≈ 12,4 MB de um quadro 4K.
3. O grafo atual roda sobre o quadro reduzido: `select(scene)`, conversão RGB, cinza, `INTER_AREA` para 640×360, pHash e PNG.

A resolução de análise é um parâmetro (`analysisHeight`, padrão 540) e fica acima de 360 para preservar a sensibilidade do score de cena. O valor final é decidido pelo gate.

### Consequências

- O score de cena muda, então o limiar padrão `0.25` pode selecionar outro conjunto de candidatos.
- O pHash e o tamanho do PNG passam a ser calculados no quadro reduzido. O desempate de `filter_similar` continua válido, porque compara quadros do mesmo pipeline.
- O cache de matching inclui `analysisMode: "gpu_scaled"` e `analysisHeight` na chave, e a versão do algoritmo ganha um sufixo próprio.
- Se o nível 2 falhar no meio do job, o job volta para o nível 1 ou para a CPU, refaz a passada de cenas do stream e registra que a análise rápida não foi aplicada. Os dois vídeos de um par sempre usam o mesmo modo de análise.

### Amostragem uniforme

O alvo de 854×480 com recorte central de 70% pode usar `scale_d3d11` com recorte na GPU, com o mesmo gate. Sem isso, a uniforme continua no nível 1.

### Gate de equivalência do nível 2

Comparado ao nível 1 na mesma máquina, em todo o corpus de [benchmarks](../melhorias-possiveis/benchmarks.md):

| Critério | Tolerância |
|---|---|
| Âncoras aceitas | Mesma quantidade ±5% por caso; cada âncora do nível 1 tem correspondente a até 1 quadro |
| Segmentos | Limites a até 1 quadro; nenhum segmento novo ou perdido acima da duração mínima |
| Áudio sincronizado | Duração final a ≤ 5 ms; deslocamento por segmento a ≤ 1 quadro |
| Ganho | Tempo de cenas ≥ 25% menor que o nível 1 em `uhd`; sem piora em `hd` |

Se todos os casos de uma classe de resolução passarem, o nível 2 pode ser ligado automaticamente naquela classe (por exemplo, só em `uhd`). Caso contrário, ele fica como opção manual do modo profissional, com o aviso "Pode escolher pontos de sincronização ligeiramente diferentes da análise padrão".

## Nível 3: comparação na GPU

### Quando implementar

Só depois da medição MTR-09 com o nível 1 ativo, se `matchTemplate` representar pelo menos 25% do tempo do matching no caso de referência. Antes de levar algo para a GPU, verifique o tamanho do PNG: ele é calculado para cada quadro de cena (`scene.cpp:315`), não pode ir para a GPU e tem correção na CPU (MTR-09).

O pHash fica na CPU. Ele é uma DCT 32×32 por quadro e não justifica transferência.

### Rota preferida: OpenCV T-API (OpenCL)

- Habilita `WITH_OPENCL` no `build-opencv.sh`. O OpenCV carrega o `OpenCL.dll` do driver em tempo de execução, sem dependência de build.
- Funciona em NVIDIA, AMD e Intel.
- As imagens 640×360 dos candidatos ficam em `cv::UMat` na GPU durante a busca, para não reenviar o mesmo quadro a cada comparação.
- Use o mesmo adaptador da decodificação quando o OpenCL expuser o mesmo dispositivo (comparação pelo LUID via `cl_khr_device_uuid`/`cl_ext`); se não, use o adaptador de alto desempenho.

### Rota alternativa: CUDA

`cv::cuda::TemplateMatching` só entra se a rota OpenCL ficar abaixo da meta numa GPU NVIDIA. Ela exige OpenCV compilado com CUDA, aumenta a distribuição em centenas de MB com as bibliotecas de runtime e só funciona em NVIDIA. Se adotada, é um artefato separado ("pacote de aceleração NVIDIA"), nunca o instalador padrão.

### Decisões idênticas

A GPU calcula os scores em ponto flutuante com ordem de operações diferente da CPU. Para que as decisões fiquem iguais às da CPU:

1. A GPU calcula o mapa de scores de todos os candidatos.
2. A CPU recalcula o score do melhor candidato e de qualquer candidato com score a menos de `0,002` do limiar (`0,7` por padrão) ou do segundo melhor.
3. A decisão final usa sempre o valor recalculado na CPU.

Com isso, a GPU funciona como pré-filtro, e a decisão continua exata enquanto o erro de ponto flutuante for menor que a margem. O gate mede esse erro máximo.

### Gate do nível 3

- Mesmas âncoras, scores registrados e motivos de rejeição que o nível 1 em todos os casos do corpus.
- Erro absoluto máximo entre os scores da GPU e da CPU registrado; precisa ficar abaixo de `0,002`.
- Ganho ≥ 15% no tempo total do matching no caso de referência; caso contrário, o nível não é distribuído.
