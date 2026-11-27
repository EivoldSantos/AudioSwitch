# Detecção de GPU e capacidades

A detecção roda no core, sem participação da UI, e responde a três perguntas: quais adaptadores existem, o que cada um decodifica e codifica, e se a decodificação dele produz os mesmos pixels da CPU.

## Enumeração de adaptadores

1. Use `IDXGIFactory6::EnumAdapterByGpuPreference` duas vezes, com `DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE` e `DXGI_GPU_PREFERENCE_MINIMUM_POWER`, para saber qual adaptador é o discreto e qual é o integrado em notebooks híbridos.
2. Para cada adaptador, registre nome, `VendorId`, `DeviceId`, `SubSysId`, `Revision`, LUID, memória dedicada e compartilhada e versão do driver (`IDXGIAdapter::CheckInterfaceSupport` com `IDXGIDevice`).
3. Descarte o Microsoft Basic Render Driver (`VendorId 0x1414`, flag `DXGI_ADAPTER_FLAG_SOFTWARE`) e adaptadores sem suporte a vídeo D3D11.
4. Identifique o fabricante por `VendorId`: `0x10DE` NVIDIA, `0x1002` AMD, `0x8086` Intel. Outros fabricantes usam só D3D11VA e Media Foundation.

O LUID muda a cada boot e serve só para abrir o dispositivo na sessão atual. A identidade persistente do adaptador é `VendorId + DeviceId + SubSysId + Revision`, e a do driver é a versão completa.

## Capacidades de decodificação

Para cada adaptador, crie um `ID3D11Device` com `D3D11_CREATE_DEVICE_VIDEO_SUPPORT` e consulte `ID3D11VideoDevice::GetVideoDecoderProfile` e `CheckVideoDecoderFormat`. A consulta é barata (dezenas de milissegundos) e não decodifica nada.

| Codec | Perfis consultados | Formato de superfície |
|---|---|---|
| H.264 | High, Main, Baseline (VLD) | NV12 |
| HEVC | Main, Main10; Main 4:2:2/4:4:4 quando o perfil existir | NV12, P010, Y210, Y410 |
| AV1 | Profile 0 8 e 10 bits | NV12, P010 |
| VP9 | Profile 0, Profile 2 | NV12, P010 |
| MPEG-2, VC-1 | Main | NV12 |

Registre também a resolução máxima por perfil com `GetVideoDecoderConfigCount` e `CheckVideoDecoderFormat` para 1920×1080, 3840×2160 e 7680×4320. Um codec é declarado suportado por perfil, profundidade de bits, subamostragem de croma e classe de resolução, nunca só pelo nome.

H.264 4:2:2, H.264 10 bits (Hi10P) e entrelaçado com MBAFF/PAFF não têm suporte de hardware na maioria das GPUs. Eles caem na CPU pelo próprio resultado da consulta, sem lista fixa no código.

## Capacidades de codificação (preview)

Consulte, em ordem e por adaptador, a disponibilidade dos encoders H.264 do FFmpeg com abertura real de uma sessão de 256×144 e um quadro:

1. `h264_nvenc` em NVIDIA.
2. `h264_amf` em AMD.
3. `h264_qsv` em Intel (se a fase G6 incluir QSV).
4. `h264_mf` com `hw_encoding=1` em qualquer adaptador.
5. `h264_mf` em software (MFT da Microsoft), presente no Windows sem edição N.

O primeiro que abrir é o encoder do preview naquele adaptador. Uma falha de abertura não é erro da aplicação: é capacidade ausente.

## Autoteste de paridade

O binário embute clipes curtos de teste (H.264 8 bits, HEVC 8 e 10 bits, AV1 8 e 10 bits e VP9, 320×180, 48 quadros, com mudança de cena e croma colorida). Eles são gerados no build pelas ferramentas de fixtures e somam poucas centenas de kB.

Para cada combinação codec × adaptador declarada suportada:

1. Decodifique o clipe pela CPU e pela rota do nível 1 ([04](04-decodificacao.md)), incluindo a conversão para o formato de software.
2. Compare o hash de cada plano de cada quadro, o PTS, a ordem e o número de quadros.
3. Qualquer diferença marca a combinação como `parity_failed`. Ela fica fora do modo `auto` e aparece no diagnóstico de hardware.

O autoteste leva menos de 2 segundos por adaptador. Ele não substitui a verificação no conteúdo real; os erros de decodificação durante o job são tratados em [07](07-falhas-e-fallback.md).

## Quando detectar

| Momento | O que roda |
|---|---|
| Criação do engine | Enumeração e leitura do cache de capacidades. Sem decodificação; menos de 300 ms |
| Primeiro uso após instalar, atualizar o app ou trocar driver/adaptador | Consulta de capacidades e autoteste, em segundo plano, com prioridade baixa |
| Primeiro job antes do autoteste terminar | O job usa CPU, ou espera até 3 s pelo autoteste do codec que precisa |
| "Detectar novamente" nas configurações | Tudo de novo, ignorando o cache |
| `WM_DEVICECHANGE`, retorno de suspensão ou dispositivo removido | Nova enumeração; o autoteste só roda de novo se a identidade mudou |

## Cache de capacidades

Arquivo JSON versionado no diretório de dados local, separado do cache de matching e fora da limpeza de cache descartável:

```json
{
  "schemaVersion": 1,
  "appVersion": "0.0.0",
  "ffmpegRevision": "17de9f85972c89b5dd81378bea7b80b67b3af7f0",
  "adapters": [
    {
      "key": "10de:2786:00000000:a1",
      "name": "NVIDIA GeForce RTX 4070",
      "vendor": "nvidia",
      "driver": "32.0.15.6614",
      "dedicatedMiB": 12010,
      "role": "high_performance",
      "decode": [
        { "codec": "hevc", "profile": "main10", "chroma": "420", "bitDepth": 10, "maxWidth": 8192, "maxHeight": 8192, "parity": "passed" }
      ],
      "previewEncoder": "h264_nvenc",
      "measurements": [],
      "quarantine": []
    }
  ]
}
```

Invalide a entrada do adaptador quando a versão do app, a revisão do FFmpeg, a versão do driver ou a identidade mudarem. Arquivo corrompido equivale a cache vazio. Medições e quarentena são descritas em [03](03-politica-automatica.md) e [07](07-falhas-e-fallback.md).
