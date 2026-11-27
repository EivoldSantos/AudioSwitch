# Nível 1: decodificação de vídeo na GPU

O nível 1 troca apenas quem decodifica. O quadro que entra no grafo `buffer → select(scene) → format` tem os mesmos pixels, o mesmo formato, os mesmos tempos e os mesmos metadados que a decodificação por software produziria. Todo o restante do matching continua igual.

## Componente

Novo módulo `core/src/hw/`, consumido por `scene.cpp`, `grab.cpp` e pelo preview:

| Arquivo | Responsabilidade |
|---|---|
| `hw_device.{hpp,cpp}` | Enumeração DXGI, criação do `ID3D11Device` no adaptador escolhido e do `AVHWDeviceContext` D3D11VA |
| `hw_caps.{hpp,cpp}` | Consulta de perfis, autoteste de paridade e cache de capacidades ([02](02-deteccao-e-capacidades.md)) |
| `hw_policy.{hpp,cpp}` | Escolha de backend e adaptador por stream ([03](03-politica-automatica.md)) |
| `video_decoder.{hpp,cpp}` | Decoder único com rota CPU ou D3D11VA; sempre entrega quadros de software no formato da rota CPU |

Contrato do `VideoDecoder`:

```cpp
struct DecodeOptions {
    Backend backend;          // Cpu ou D3D11va, já decidido pela política
    AdapterKey adapter;       // ignorado em Cpu
    int cpu_threads;          // 0 = automático; usado só em Cpu
};

class VideoDecoder {
public:
    bool open(AVStream *stream, const DecodeOptions &options, std::string &error);
    int send(const AVPacket *packet);   // mesma semântica de avcodec_send_packet
    int receive(AVFrame *out);          // quadro de software, já convertido
    void flush();                       // para seek em grab.cpp
    DecodeReport report() const;        // backend efetivo, adaptador, quadros, tempos, motivo de fallback
};
```

`scene.cpp` e `grab.cpp` substituem o `AVCodecContext` próprio por `VideoDecoder`, sem outra mudança de lógica.

## Abertura na rota D3D11VA

1. Crie o `AVHWDeviceContext` a partir do `ID3D11Device` do adaptador escolhido (`av_hwdevice_ctx_alloc` + `AVD3D11VADeviceContext`), e não pelo índice de `av_hwdevice_ctx_create`. Assim o adaptador usado é exatamente o da política.
2. Configure `hw_device_ctx`, um callback `get_format` que aceita `AV_PIX_FMT_D3D11` e devolve o formato de software quando o hardware recusar, `extra_hw_frames = 4` e `thread_count = 1`.
3. Não use `AV_HWACCEL_FLAG_ALLOW_PROFILE_MISMATCH`. Perfil não declarado vai para a CPU, nunca para decodificação aproximada.
4. Na mesma abertura, decodifique os 8 primeiros quadros também pela CPU (**sentinela de paridade**). Compare os planos depois da conversão. Divergência encerra a rota GPU para o stream e conta para a quarentena ([07](07-falhas-e-fallback.md)).
5. Registre o formato de pixel que a CPU entregou no primeiro quadro (`yuv420p`, `yuvj420p`, `yuv420p10le`, `yuv422p10le`…). Esse é o **formato alvo** do stream.

## Conversão para o formato alvo

`av_hwframe_transfer_data` copia a superfície para a RAM em NV12, P010, Y210 ou Y410. A conversão para o formato alvo é feita por código próprio, exato, sem `swscale`, porque `swscale` pode arredondar:

| Superfície | Formato alvo | Conversão |
|---|---|---|
| NV12 | `yuv420p` ou `yuvj420p` | Copia o plano Y; separa U e V do plano intercalado |
| P010 | `yuv420p10le` | Desloca cada amostra 6 bits para a direita; os 6 bits baixos precisam ser zero, senão é divergência |
| Y210 | `yuv422p10le` | Separa Y, U e V e desloca 6 bits |
| Y410 | `yuv444p10le` | Extrai os campos de 10 bits de cada palavra de 32 bits |

Depois da conversão:

- Copie as propriedades com `av_frame_copy_props`: `pts`, `best_effort_timestamp`, `duration`, `sample_aspect_ratio`, faixa, matriz, primárias, transferência, flags de entrelaçamento, `key_frame` e `pict_type`.
- Confira largura e altura contra o primeiro quadro da CPU. Superfícies alinhadas (1088 linhas em 1080p) precisam chegar recortadas.
- Quadro com `AV_FRAME_FLAG_CORRUPT` ou `decode_error_flags` diferente de zero invalida a passada na GPU. O tratamento de erro do hardware não é igual ao do software, e a paridade só vale para fluxos íntegros.

A conversão pode usar SIMD (SSE2/AVX2), desde que o teste de paridade compare a versão vetorizada com a escalar.

## Paralelismo dentro do stream

A decodificação na GPU e o `select(scene)` na CPU se sobrepõem:

1. Uma thread alimenta pacotes, recebe superfícies, transfere e converte.
2. Uma fila limitada de 4 quadros de software liga essa thread ao grafo de filtros atual.
3. A fila limita a memória: 4 quadros 4K de 10 bits somam ≈ 100 MB.

Cancelamento é verificado nas duas threads a cada quadro, mantendo a meta de p95 < 2 s.

## Amostragem uniforme (`grab.cpp`)

- Reutilize o mesmo `VideoDecoder` em todos os seeks do stream; `flush()` chama `avcodec_flush_buffers`, que funciona com hwaccel. Abrir uma sessão por seek anula o ganho.
- A política pode manter `grab.cpp` na CPU mesmo quando as cenas usam GPU (intervalos longos, [03](03-politica-automatica.md)).

## Mudanças no meio do fluxo

Uma mudança de resolução ou de SPS faz o libavcodec chamar `get_format` de novo. Se o novo perfil não tiver suporte, o callback devolve o formato de software e o decoder continua na CPU. O formato alvo não muda, então o grafo não percebe. O `DecodeReport` registra a troca.

## AV1 sem GPU

O decoder `av1` interno do FFmpeg só funciona com hwaccel. No build atual não existe decodificação AV1 por CPU, porque `libdav1d` não está habilitado.

Default de projeto: a fase G0 adiciona `libdav1d` (BSD-2-Clause) como decoder de software de AV1. Assim o AV1 tem fallback e autoteste de paridade como os demais codecs. Enquanto isso não for feito, AV1 sem GPU compatível falha com `unsupported_codec` e a mensagem "Este vídeo usa AV1, que precisa de uma GPU compatível neste computador", e o autoteste de AV1 fica `not_verifiable`.

## Gate do nível 1

- Autoteste e sentinela passam em todas as combinações suportadas da matriz de hardware ([10](10-testes-e-sequencia.md)).
- Os 36 casos de âncoras e os 34 CSVs de segmentos são idênticos entre `--hwaccel cpu` e `--hwaccel gpu` em cada máquina da matriz.
- Nenhuma regressão de cancelamento, memória ou temporários em relação à rota CPU.
