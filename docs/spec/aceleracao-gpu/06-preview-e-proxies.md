# Preview e proxies na GPU

Hoje `as_preview` só remuxa vídeo H.264, MPEG-4 ou MJPEG (`mux.cpp:1424`). Fontes HEVC, AV1, VP9, VC-1 e MPEG-2 recebem `unsupported_preview`, e o usuário fica sem preview justamente nos arquivos mais pesados. Com a GPU, o core decodifica a fonte e codifica um proxy H.264 que o WebView2 sempre reproduz.

O áudio do preview segue a rota atual, sem mudança.

## Decisão por fonte

1. **Codecs que o WebView2 reproduz.** Na inicialização, a UI consulta `HTMLVideoElement.canPlayType` e `MediaSource.isTypeSupported` para `avc1`, `hvc1`/`hev1`, `av01` e `vp09` com os perfis relevantes e envia o resultado ao core como capacidade da sessão (`playableCodecs`).
2. **Remux.** Se o codec e o perfil da fonte estão em `playableCodecs`, remuxe como hoje. Isso inclui HEVC quando o Windows tem a extensão HEVC e a GPU suporta.
3. **Proxy.** Nos demais casos, inclusive H.264 10 bits (Hi10P) e 4:2:2, gere o proxy descrito abaixo.

## Proxy

| Parâmetro | Valor |
|---|---|
| Codec | H.264 High, 8 bits, 4:2:0 |
| Resolução | Altura 720 com aspecto preservado, ou a altura de origem se menor |
| Quadros | Mesmos timestamps da fonte, sem reamostragem de fps, para que seek e mapeamento de tempo continuem exatos |
| GOP | Quadro-chave a cada 1 s, para seek rápido na timeline |
| Qualidade | Qualidade constante (CQ/QP ≈ 26), sem alvo de bitrate |
| Cor | BT.709, faixa limitada, com tags no stream |
| Contêiner | MP4 `faststart`, como o remux atual |

### Rota sem cópia

Quando o decoder e o encoder estão no mesmo adaptador, o quadro não sai da GPU:

1. Decodificação D3D11VA ([04](04-decodificacao.md)), sem conversão para software, porque o preview não exige paridade bit a bit.
2. Redução e conversão de cor com `scale_d3d11`.
3. Envio da superfície D3D11 direto ao encoder (`h264_nvenc`, `h264_amf` e `h264_mf` aceitam `AV_PIX_FMT_D3D11`).

Se o adaptador do encoder for outro, ou se o encoder não aceitar superfícies D3D11, o quadro é copiado para a RAM e enviado como NV12.

### HDR

Fontes HDR10 e HLG viram proxy SDR. Na v1, a conversão de cor do `scale_d3d11` produz cores aproximadas, e a UI mostra "Cores aproximadas (vídeo HDR)" no player. O mapeamento de tons pelo processador de vídeo D3D11 (`VideoProcessorSetStreamColorSpace1`) fica como evolução.

## Cadeia de encoders

Em ordem, usando a capacidade registrada em [02](02-deteccao-e-capacidades.md):

1. `h264_nvenc` (NVIDIA)
2. `h264_amf` (AMD)
3. `h264_qsv` (Intel, se a fase G6 incluir QSV)
4. `h264_mf` com encoder de hardware
5. `h264_mf` em software (MFT da Microsoft)
6. Preview indisponível

Uma falha de abertura ou de codificação passa para o próximo item e recomeça o proxy do clipe atual. Se nada funcionar, o preview mostra "Não foi possível gerar o preview deste vídeo neste computador", com o motivo no detalhe. O processamento do job não é afetado.

Windows N sem o Media Feature Pack não tem os itens 4 e 5. Nesse caso, o detalhe do erro indica a instalação do pacote.

## Concorrência e ciclo de vida

- O preview usa a sessão reservada por adaptador ([03](03-politica-automatica.md)) e tem prioridade sobre a decodificação de jobs em lote.
- Os proxies continuam pertencendo ao job e à revisão ([12 · Preview](../12-preview-e-diagnostico.md)). Um proxy só é declarado pronto depois que o arquivo foi finalizado e verificado (E31).
- Cancelar ou trocar de revisão interrompe a codificação entre quadros e remove o parcial.
- O progresso do proxy é emitido por clipe e por quadro codificado, como evento de artefato.

## Gate

- Fontes HEVC 8/10 bits, AV1, VP9, VC-1, MPEG-2 e H.264 Hi10P do corpus geram preview reproduzível no WebView2 em cada máquina da matriz.
- Seek no proxy cai a até 1 quadro do timestamp pedido.
- Tempo até o primeiro quadro (MTR-10) medido com remux, proxy por GPU e proxy por `h264_mf` em software.
- Sem `libx264`: o build continua sem `--enable-gpl` ([09](09-build-e-distribuicao.md)).
