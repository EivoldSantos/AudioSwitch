# Falhas e fallback

Uma falha de GPU nunca é falha do job, a menos que o usuário tenha exigido GPU (`--require-gpu`). O core troca para a CPU, registra o motivo e continua.

## Matriz de falhas

| Falha | Detecção | Ação | O que o usuário vê |
|---|---|---|---|
| Nenhuma GPU de vídeo (VM, área de trabalho remota, Basic Render Driver) | Enumeração vazia | CPU em tudo | Configurações: "Nenhuma GPU compatível encontrada. O AudioSwitch usa a CPU normalmente." |
| Falha ao criar o dispositivo D3D11 ou driver antigo | `D3D11CreateDevice` falha ou não expõe vídeo | Adaptador marcado indisponível nesta sessão | Configurações mostram o adaptador como indisponível, com a sugestão de atualizar o driver |
| Perfil, profundidade ou resolução sem suporte | Capacidades ([02](02-deteccao-e-capacidades.md)) | CPU para o stream | Diagnóstico: "CPU — HEVC 4:2:2 não é suportado por esta GPU" |
| Autoteste ou sentinela divergentes | Hash de planos diferente | CPU para o stream; conta para a quarentena | Diagnóstico com o motivo |
| Sessão ocupada ou limite do driver | `ENOMEM`/`E_OUTOFMEMORY` na abertura, erro de sessão do NVENC | CPU no modo `auto`; espera até 30 s no modo `gpu` | Diagnóstico: "CPU — GPU ocupada" |
| Memória de vídeo esgotada | Falha de alocação do pool de quadros | CPU para o stream; −1 sessão no adaptador até o fim da sessão do app | Diagnóstico |
| Erro de decodificação no meio do stream | Erro de `send`/`receive`, quadro corrompido | Refaz a passada de cenas do stream na CPU desde o início | Diagnóstico; progresso da etapa volta ao início |
| Dispositivo removido ou travado (TDR, atualização de driver, eGPU desconectada, suspensão) | `DXGI_ERROR_DEVICE_REMOVED`, `DEVICE_HUNG`, `DEVICE_RESET` | Todos os streams do adaptador voltam para a CPU; nova enumeração antes de abrir sessões | Aviso não modal na fila: "A GPU ficou indisponível; os jobs continuaram na CPU" |
| Driver travado sem erro | Watchdog: nenhum quadro por 10 s com pacotes enviados | Abandona o contexto numa thread separada, sem reutilizá-lo; CPU para o stream; adaptador instável nesta sessão | Igual ao anterior |
| Queda do processo durante uso da GPU | Marcador de sessão aberta encontrado no reinício | Quarentena imediata da combinação | Aviso único ao reabrir (ver abaixo) |
| Encoder do preview falha | Erro de abertura ou codificação | Próximo encoder da cadeia ([06](06-preview-e-proxies.md)) | Nada, se outro encoder funcionar |

Refazer a passada desde o início é a regra da v1, porque o estado do `select(scene)` depende do quadro anterior. Retomar a partir de um quadro-chave só entra depois de provar que produz as mesmas cenas.

## Cancelamento e watchdog

- O pedido de cancelamento é atendido entre quadros nas duas threads do decoder ([04](04-decodificacao.md)), com p95 < 2 s.
- Uma chamada presa no driver não pode bloquear o cancelamento. O worker devolve o controle, marca o contexto como abandonado e não o libera, porque liberar um dispositivo travado pode bloquear de novo. O vazamento fica limitado a um contexto por adaptador por sessão do app; depois disso, o adaptador fica indisponível até reiniciar o app.

## Proteção contra queda

Uma falha dentro do driver pode derrubar o processo. Para não entrar em ciclo de quedas:

1. Antes de abrir uma sessão de hardware, o core grava um marcador (`adapterKey`, `driver`, codec, classe e job) no cache de capacidades, com escrita atômica.
2. Ao fechar a sessão normalmente, o marcador é removido.
3. Na criação do engine, um marcador presente indica que o processo terminou com a sessão aberta. A combinação é posta em quarentena, e a recuperação do job ([09 · Fila](../09-fila-lote-e-recuperacao.md)) segue normalmente na CPU.
4. A UI mostra uma vez: "O AudioSwitch fechou inesperadamente enquanto usava a GPU *NVIDIA GeForce RTX 4070* com vídeo HEVC 10 bits. A GPU deixou de ser usada para esse tipo de vídeo até a próxima atualização do driver." O aviso tem as ações "Entendi" e "Reativar".

## Quarentena

| Regra | Valor |
|---|---|
| Escopo | Adaptador + versão do driver + codec + profundidade + croma + classe de resolução |
| Entrada automática | 1 queda ou travamento; ou 2 falhas em tempo de execução em 7 dias; ou 1 divergência de paridade |
| Saída automática | Mudança da versão do driver, do app ou da revisão do FFmpeg |
| Saída manual | "Reativar" nas configurações; o autoteste roda de novo antes do próximo uso |
| Efeito | A combinação deixa de ser usada nos modos `auto` e `gpu` |

## Garantias

- Como o nível 1 é idêntico à CPU, trocar de backend no meio de um job não altera âncoras nem segmentos.
- Nos níveis 2 e 3, o fallback recalcula o par de vídeos no modo de análise efetivamente usado. O registro e a chave de cache refletem esse modo, não o pedido.
- Nenhum fallback cria arquivo fora do staging do job nem deixa temporários.
