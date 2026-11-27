# Baseline, metas e metodologia reproduzível

## Resultado atual verificável

### Performance

Não há baseline publicado com tempo por etapa/total, hardware, cinco repetições, mediana/variação e picos de CPU/RAM/I/O. Portanto, o percentual atual para redução de tempo, CPU, RAM ou I/O é **não medido**. Nenhum número do tamanho de executável/instalador ou do tempo para compilar é métrica de throughput do processamento.

### Paridade funcional existente

Os registros de golden/caracterização informam: 37 casos de áudio com duração a até 5 ms do oráculo; 12 limites WAV com samples idênticos; 71 streams de legenda em paridade; 34 CSV de segmentos iguais; validações de mux para capítulos/anexo/hash e reentrância. São resultados funcionais de fixtures, não desempenho geral nem prova de 100% para formatos declarados.

### Usabilidade e estabilidade

O transcript traz correções recentes de UI e progresso; a spec de fase 6 declara player WebView2 não validado. Não há evidência medida de input latency, atualização ponta a ponta de progresso, cancelamento <2 s, lote real de 100, leak em execução prolongada ou limpeza após crash.

## Metas iniciais da auditoria

| Indicador | Baseline atual | Meta-alvo para candidato |
|---|---|---|
| Tempo total | não medido | redução >=20%, quando possível; sem piorar qualidade |
| Throughput | não medido; fórmula precisa ser padronizada | +25%; reportar MB/s de entrada e hora de mídia por hora |
| Pico de RAM | não medido | -20%, sem perda de velocidade; alvo condicionado a curva de referência |
| CPU | não medido | -15% para mesma carga, ou justificar ganho de tempo/limite físico |
| I/O | sem bytes por fase | eliminar leituras/escritas/cópias comprovadamente redundantes |
| UI | não medido no runtime | p95 <100 ms em ação comum durante carga |
| Progresso | scheduler poll 400 ms, extremo UI não medido | p99 ponta a ponta <=500 ms |
| Cancelamento | sem latência aferida; cancel não chega comprovadamente a operações nativas longas | p95 pedido→worker parado <2 s em cada fase |
| Batch | sem teste de 100 arquivos reportado | >=100 arquivos sem travamento, estado perdido ou erro não esperado |
| Leak | sem séries longas publicadas | nenhum crescimento contínuo injustificado após aquecimento/caches |
| Temporários | cleanup normal documentado; crash/kill sem prova | zero temporários próprios após terminal state e recuperação verificada após crash |
| Integridade | subset de goldens | 100% dos casos da matriz passam |
| Qualidade AV | copy em subset; algumas rotas recodificam | sem recodificar quando copy compatível; decisão explícita nos demais casos |

Metas são referências, não permissão para sacrificar integridade, estabilidade ou áudio/vídeo. Se CPU/disco já saturarem o limite físico, o relatório deve mostrar a saturação e manter objetivo de não regressão.

## Corpus e manifesto

Versionar manifesto dos arquivos de teste com SHA-256, tamanho, licença/origem, codec/container/duração/resolução/FPS, taxa/canais de áudio, número de streams e configuração. Matriz mínima:

1. MKV e MP4 com 480p, 1080p e 4K; curto, longo e VFR/CFR.
2. H.264, HEVC 8/10-bit, AV1 somente se a build declarar suporte; AAC, AC3, FLAC e PCM.
3. Uma/múltiplas tracks de vídeo/áudio, legendas SRT/ASS/PGS/VobSub, capítulos e attachments/fontes.
4. Mono/multicanal, drift, offset, silêncio, cortes, cenas repetidas e mídia parcialmente corrompida para teste de erro.
5. Caso de áudio de 2 h a 48 kHz estéreo para memória, casos 4K longos para decode/matching e 100+ pares variados para batch.

Fixtures existentes podem servir a paridade, mas tamanho/duração reais devem acompanhar cada resultado. Não publicar mídia sem licença.

## Ambiente controlado

Registrar: commit e dirty diff; flags/build; versões FFmpeg/OpenCV/core; CPU, logical cores, RAM, Windows/build, power plan; GPU/driver se aplicável; modelo de disco/filesystem/volume e espaço livre; local de origem/destino; concorrência; configurações JSON; hashes de fixtures; temperatura/throttling se disponível; cache cold/warm. Comparar baseline/candidato no mesmo hardware, build mode e condições.

## Protocolo

1. Construir baseline e candidato com mesmas flags e executar na mesma máquina. Não alterar fixtures/config durante o par.
2. Fazer no mínimo cinco rodadas válidas por caso. Guardar todas as amostras; excluir somente causa documentada. Se variabilidade alta, aumentar amostras.
3. Separar cache frio e quente; não misturar resultados. Fazer aquecimento explícito quando indicado.
4. Rodar job individual e sequência. Fazer sweep de paralelismo 1, 2, 4, 8 e limites plausíveis de memória/threads; interromper pontos que ameacem estabilidade e registrar motivo.
5. Medir por etapa e end-to-end: probe, extração/decode, matching, áudio, encode, mux/verify/commit, preview, persistência e UI.
6. Recolher timers monotônicos e contadores de processo/SO (ETW/WPR ou equivalente): CPU-time e wall, working set, private bytes, threads, bytes read/write, IOPS/latência, temporários, handles. Diferenciar CPU total e % de processadores lógicos.
7. Medir UI input-to-render p50/p95/p99, atualização progress nativa→UI e resposta sob job ativo. Medir cancel pedido→worker parado e limpeza.
8. Rodar batch de 100 com mix válido/falha; reiniciar durante fila e verificar estado/recovery.
9. Após cada caso, validar status, duração, streams/tags/chapters/attachments/timestamps, hash de payloads stream-copy quando aplicável, checks de áudio/legenda e inexistência de temporários.

## Métricas e relatório

- Tempo total: monotônico, desde submissão até output validado/publicado; publicar cada fase.
- MB/s: bytes de entrada lógica/tempo total; acrescentar leitura física do SO quando disponível e horas de mídia processadas por hora real.
- CPU: CPU-seconds e utilização normalizada por logical processors, separadas.
- RAM: pico private bytes e working set do processo e por job; declarar cache.
- I/O: bytes de leitura/escrita lógica/física, latência, quantidade/tamanho de temporários por fase.
- Estatística: todas as amostras, mediana, MAD, min/max; p95 quando houver amostras suficientes; comparar razão de medianas e regressões por caso.
- JSON de saída: `caseId`, hashes, config, ambiente, build, `cacheMode`, repetição, tempos por etapa, CPU, memória, I/O, threads, cancel latency, inventário de saída, qualidade e temporários restantes.

## Regra de aceitação

Só aceitar ganho se baseline e candidato tiverem mesma entrada/config/saída semântica e medições comparáveis. Não aprovar ganho de tempo/RAM se houver corrupção, regressão de qualidade, cancel lento ou output indevidamente substituído. Relatar casos que pioraram; não esconder média global atrás de ganho em arquivos pequenos. Toda meta atingida deve apontar relatório JSON e hashes.
