# Interface, API e dados

## Experiência do usuário

O usuário comum não vê nada novo no assistente. Ele vê a GPU em três lugares: no rótulo da etapa em andamento, no diagnóstico do job e na tela de configurações. Nenhuma mensagem aparece quando o modo `auto` escolhe a CPU por ser mais rápida ou por falta de suporte.

### Configurações → Aceleração por GPU

Nova seção em `screens/settings.tsx`, depois do limite de jobs simultâneos.

**Sempre visível:**

| Elemento | Conteúdo |
|---|---|
| Cartão de estado | Nome da placa, driver e selos dos codecs aceitos ("H.264 · HEVC 10 bits · AV1 · VP9"), encoder do preview e estado ("Em uso", "Disponível", "Indisponível") com texto, não só cor. Um cartão por adaptador em notebooks híbridos |
| Uso da GPU | Seletor: **Automático (recomendado)**, **Somente CPU**, **Preferir GPU** |
| Dica | "No modo automático, o AudioSwitch usa a placa de vídeo para ler os vídeos quando isso deixa a análise mais rápida. O resultado da sincronização é o mesmo." |
| Sem GPU | "Nenhuma GPU compatível encontrada. O AudioSwitch usa a CPU normalmente." |

**Avançado (modo profissional, recolhido por padrão):**

| Controle | Padrão | Observação |
|---|---|---|
| Placa preferida | Automático | Lista os adaptadores; "Automático" segue as regras de [03](03-politica-automatica.md) |
| Economia de energia na bateria | Ligado | Na bateria, prefere a GPU integrada |
| Sessões de vídeo por placa | 2 (discreta) / 1 (integrada) | 1 a 8 |
| Preview com GPU | Ligado | Desligado força `h264_mf` em software ou remux |
| Análise rápida na GPU (nível 2) | Desligado | Aviso: "Pode escolher pontos de sincronização ligeiramente diferentes da análise padrão". Some da tela se o build não incluir o nível |
| Comparação na GPU (nível 3) | Desligado | Só aparece se o build incluir o nível |
| Detectar novamente | — | Refaz enumeração, capacidades e autoteste |
| Testar desempenho | — | Roda a comparação de [03](03-politica-automatica.md); mostra quadros por segundo de CPU e GPU por codec |
| Combinações desativadas | — | Lista da quarentena com motivo e data, e o botão "Reativar" |

### Assistente

- Modo simples: nada muda.
- Modo profissional, grupo "Recursos": "Uso da GPU neste job" com **Usar configuração global** (padrão), Automático, Somente CPU e Preferir GPU.

### Fila e diagnóstico

- Rótulo da etapa: "Analisando cenas · GPU (RTX 4070)" ou "Analisando cenas · CPU".
- Nova tabela **Hardware** no diagnóstico, uma linha por stream e etapa: backend, adaptador, motivo, quadros por segundo e fallbacks ocorridos.
- Fallback durante o job: entrada no log com severidade informativa. Aviso não modal na fila só para dispositivo removido ou travado, e para fallback quando o modo é `gpu`.
- O aviso único de queda descrito em [07](07-falhas-e-fallback.md).

Todos os textos entram em `i18n.ts` em português e inglês. Nomes de placas, drivers e codecs não são traduzidos.

## Preferências

Novos campos em `AppPrefs` (`types.ts`), persistidos como as demais preferências:

```ts
gpu: {
  mode: "auto" | "cpu" | "gpu";        // padrão "auto"
  adapter: string | null;              // adapterKey; null = automático
  batterySaver: boolean;               // padrão true
  sessionsPerAdapter: number | null;   // null = padrão por tipo de adaptador
  preview: boolean;                    // padrão true
  fastAnalysis: boolean;               // nível 2, padrão false
  gpuCompare: boolean;                 // nível 3, padrão false
}
```

## JobConfig

| Campo | Tipo | Efeito |
|---|---|---|
| `hwaccel` | `"inherit" \| "auto" \| "cpu" \| "gpu"` | Padrão `inherit`, que resolve para a preferência global quando o job é criado |
| `gpuAdapter` | `string \| null` | Fixa o adaptador do job |
| `fastAnalysis` | `boolean` | Nível 2; entra na chave do cache de matching |
| `gpuCompare` | `boolean` | Nível 3; entra no registro do job |

A configuração efetiva congelada no início do job guarda o valor resolvido de cada campo e o registro de decisão por stream ([03](03-politica-automatica.md)). Reabrir o projeto em outra máquina mantém `hwaccel` e recalcula a decisão; no nível 1, isso não muda o resultado.

## ABI C

| Função | Retorno |
|---|---|
| `as_hw_info(const char *options_json)` | JSON com `schemaVersion`, `ok`, adaptadores, capacidades, encoders do preview, quarentena e estado do autoteste |
| `as_hw_redetect(void)` | Igual a `as_hw_info`, depois de ignorar o cache |
| `as_hw_benchmark(const char *options_json)` | Operação longa com progresso e cancelamento, executada como job interno sem slot de lote |
| `as_hw_reenable(const char *combination_json)` | Remove uma combinação da quarentena |
| `as_set_session_caps(const char *json)` | A UI envia `playableCodecs` do WebView2 ([06](06-preview-e-proxies.md)) |

A operação de capacidades do engine ([08 · API](../08-api-e-cli.md)) ganha um resumo `hw` com a contagem de adaptadores utilizáveis e os níveis incluídos no build.

## Eventos

| Tipo | Payload |
|---|---|
| `hw.backend_selected` | `stage`, `stream`, `backend`, `adapter`, `reason` |
| `hw.fallback` | `stage`, `stream`, `from`, `to`, `reason`, `code`; severidade informativa, ou aviso no modo `gpu` |
| `hw.device_lost` | `adapter`, `affectedJobs` |
| `hw.quarantined` | combinação e motivo |
| `hw.redetected` | resumo novo de `as_hw_info` |

## CLI

| Comando ou flag | Comportamento |
|---|---|
| `hw-info [--json]` | Mostra adaptadores, capacidades, encoder do preview e quarentena. Código 0 mesmo sem GPU |
| `hw-test [--json]` | Autoteste e teste de desempenho |
| `--hwaccel auto\|cpu\|gpu` | Em `sync` e `batch`; padrão `auto` |
| `--gpu <índice\|nome\|adapterKey>` | Fixa o adaptador |
| `--gpu-sessions <n>` | Sessões de vídeo por adaptador |
| `--fast-analysis` | Liga o nível 2 |
| `--require-gpu` | Falha com código 1 se algum stream de vídeo não puder usar a GPU; serve para testes e CI |

O log humano registra a decisão de cada stream. Com saída JSON, a decisão entra no resultado estruturado.

## Persistência

| Dado | Onde |
|---|---|
| Capacidades, medições, quarentena e marcador de sessão | JSON versionado no diretório de dados local ([02](02-deteccao-e-capacidades.md)); fora da limpeza de cache |
| Decisão e `DecodeReport` por tentativa | SQLite, junto da tentativa do job; usado pelo histórico e pelos relatórios de benchmark |
| Preferências `gpu` | Configuração do usuário |
| Cache de matching | Sem mudança de chave no nível 1; `analysisMode` e `analysisHeight` entram na chave no nível 2 |
