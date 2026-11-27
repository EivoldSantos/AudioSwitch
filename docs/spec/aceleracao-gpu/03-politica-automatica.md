# Política automática

A política decide, por stream de vídeo e por etapa, qual backend usar. Ela roda no core quando o job é iniciado, e o resultado entra na configuração efetiva do job.

## Modos

| Modo | Comportamento |
|---|---|
| `auto` (padrão) | Usa a GPU quando a combinação é suportada, passou no autoteste, não está em quarentena e é estimada como mais rápida ou necessária para a vazão do lote |
| `cpu` | Nunca abre dispositivo de hardware. Reproduz o comportamento atual |
| `gpu` | Usa a GPU sempre que a combinação for suportada e tiver passado no autoteste, mesmo se a medição indicar que a CPU é mais rápida. Combinação não suportada cai na CPU com aviso visível |

O modo vale para o nível 1 e para o preview. Os níveis 2 e 3 têm opções próprias ([05](05-redimensionamento-e-comparacao.md)) e nunca são ligados pelo modo `gpu` sozinho.

## Escolha do adaptador

Default de projeto, na ordem:

1. Adaptador fixado pelo usuário, se presente e funcional.
2. Preferência da aplicação em Configurações do Windows > Sistema > Tela > Gráficos, lida pela mesma API do item 3.
3. Na tomada: `DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE`. Na bateria (`GetSystemPowerStatus`): `DXGI_GPU_PREFERENCE_MINIMUM_POWER`, porque o bloco de decodificação da iGPU consome pouco e evita acordar a GPU discreta.
4. Se o adaptador escolhido não suportar o codec, tente o outro antes de cair na CPU.

O adaptador é escolhido por stream: o vídeo de referência pode ir para a iGPU e o estrangeiro para a discreta, se for isso que a capacidade permite.

## Decisão por stream

Entradas: codec, perfil, profundidade de bits, croma, resolução, fps, adaptador, núcleos lógicos da CPU, jobs ativos e medições anteriores.

1. **Elegibilidade.** A combinação precisa estar declarada no cache, com autoteste `passed` e sem quarentena. Caso contrário: CPU, com o motivo registrado.
2. **Medição conhecida.** Se existir medição para a mesma classe (codec, bits, croma, classe de resolução, adaptador), compare a mediana de quadros por segundo da GPU e da CPU. Use a GPU se `fps_gpu ≥ 0,9 × fps_cpu`. A margem de 10% favorece a GPU porque ela libera a CPU para o restante do job.
3. **Sem medição.** Use a heurística inicial abaixo.

| Caso | Heurística inicial |
|---|---|
| HEVC, AV1, VP9 em qualquer resolução | GPU |
| Qualquer codec com 10 bits | GPU |
| Resolução acima de 1920×1080 | GPU |
| H.264, MPEG-2 ou VC-1 8 bits até 1080p, CPU com 8 núcleos lógicos ou mais | CPU |
| H.264, MPEG-2 ou VC-1 8 bits até 1080p, CPU com menos de 8 núcleos lógicos | GPU |
| Amostragem uniforme com intervalo maior que 30 s | CPU, porque cada seek reinicia o decoder e a sessão de hardware não se paga |

As classes de resolução são `sd` (≤ 576 linhas), `hd` (≤ 1080), `uhd` (≤ 2160) e `8k`.

## Aprendizado por medição

O usuário não precisa rodar benchmark. Cada passada de cenas registra quadros decodificados, tempo de parede da decodificação e backend. O core guarda as 20 medições mais recentes por classe e adaptador no cache de capacidades e usa a mediana.

Para que exista medição da CPU sem desperdiçar tempo, o core faz uma **amostra de exploração** ocasional: na primeira vez que uma classe roda na GPU, os primeiros 300 quadros do mesmo stream também são decodificados na CPU, em paralelo, com prioridade baixa. Isso acontece uma vez por classe e adaptador, e não em jobs com concorrência saturada.

A opção "Testar desempenho agora" nas configurações roda a mesma comparação com os clipes de teste em 1080p e 4K, gerados em memória a partir dos clipes embutidos por repetição de quadros, e substitui a heurística até que existam medições reais.

## Lote e concorrência

O orçamento de concorrência de [09 · Fila](../09-fila-lote-e-recuperacao.md) ganha um recurso por adaptador: **sessões de decodificação de vídeo**.

- Default: 2 sessões de decodificação por adaptador discreto e 1 por integrado. O limite é configurável no modo profissional (1 a 8).
- Uma sessão de preview é reservada por adaptador e tem prioridade, porque o preview é interativo.
- Quando um job no modo `auto` encontra todas as sessões ocupadas, ele usa a CPU em vez de esperar. Em lote, isso produz um modo **híbrido**: alguns jobs decodificam na GPU e outros na CPU ao mesmo tempo.
- No modo `gpu`, o job espera por uma sessão por até 30 s antes de cair na CPU com aviso.
- Jobs que decodificam na GPU usam `thread_count = 1` no decoder; os demais seguem o orçamento de threads da CPU (MTR-09).
- Falha ao abrir sessão por limite do driver (NVDEC e NVENC limitam sessões simultâneas em placas de consumo) conta como sessão ocupada, não como defeito do adaptador.

## Registro da decisão

A configuração efetiva do job guarda, por stream e etapa: backend (`cpu`, `d3d11va`), adaptador, motivo (`unsupported_profile`, `parity_failed`, `quarantined`, `measured_slower`, `heuristic`, `busy`, `user_cpu`, `user_gpu`, `fallback_runtime`) e a medição usada. A UI e a CLI mostram esse registro; ele não muda as âncoras, porque o nível 1 é bit a bit igual à CPU.
