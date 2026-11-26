# Arquitetura e organização do monorepo

React apresenta a aplicação. Tauri/Rust é a fronteira com o sistema operacional, empacota a UI e chama o core pela ABI C. A CLI chama o mesmo bridge. O C++ é responsável por probe, processamento, revisão temporal e saída. FFmpeg e OpenCV entram como bibliotecas estáticas. O código relevante do MKVToolNix precisa de adaptação para funcionar dentro do processo.

## Responsabilidades

| Área | Local atual ou previsto | Responsabilidade |
|---|---|---|
| Desktop | `apps/desktop` | Telas React, tradução, comandos Tauri e eventos |
| Bridge e CLI | `core-bridge` | FFI, ownership, representação Rust, binário CLI |
| Core | `core` | Algoritmos, entrada/saída de mídia, contratos e estados |
| Vendor | `native` | Fontes fixados e adaptações documentadas |
| QA | `scripts`, `tests` | Build, smoke tests, fixtures e comparação |
| Distribuição | workflows e futura área de packaging | Artefatos, avisos e evidência de Windows limpo |

## Dependências e fronteiras

- Frontend recebe DTOs versionados. Ele edita rascunhos e exibe eventos. Detecção, seleção efetiva e validação final acontecem no core.
- Rust executa operações bloqueantes fora da thread da UI. C++ devolve erros e avisos por valor. Exceções, ponteiros de objetos C++ e allocators privados ficam na implementação.
- Contextos de FFmpeg e OpenCV pertencem ao job ou à sessão de preview. O código Matroska só entra em execução paralela depois de provar reentrância.
- O pipeline recebe configuração validada e produz diagnósticos, checkpoints e referências a artefatos. Escrita persistente e publicação de saída são explicitamente coordenadas com o estado.
- Python e as ferramentas originais podem ser usadas pelo harness de comparação e pelo ambiente de build. Releases de runtime precisam passar no teste sem os executáveis de processamento no PATH.

## Integração dos componentes

| Origem | Estratégia |
|---|---|
| FFprobe | Projetar os dados do `AVFormatContext` e dos streams no contrato de probe |
| FFmpeg | APIs de libavformat, libavcodec, libavfilter, libavutil, libswresample e libswscale conforme a fase |
| OpenCV Python | Linkar módulos C++ necessários. Checar resize, matching, Laplacian e Canny com dados dourados |
| NumPy, SciPy e Pillow | Portar operações usadas e aproveitar buffers e decodificação nativos |
| ImageHash | Reproduzir pHash em C++ e verificar bits e distância de Hamming |
| MKVToolNix | Adaptar mux e edição. Encapsular opções, saídas fatais, estado e dependências |
| Tkinter e tqdm | Substituir por UI e eventos de progresso |
| ffbinaries-node | Excluir do produto. A estratégia utiliza os fontes e a toolchain de build |

## Gate

O mesmo projeto executado por UI e CLI produz configuração efetiva equivalente e artefatos semanticamente iguais. O comando Tauri devolve erros sem derrubar a janela. Fechar e reabrir um projeto não altera seus parâmetros.
