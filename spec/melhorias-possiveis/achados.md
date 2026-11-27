# Achados consolidados

As referências de arquivo e função servem de âncora; linhas podem mudar. Os relatórios por domínio detalham contexto e protocolo de aceite.

| ID | Prioridade | Achado e evidência | Impacto / complexidade / risco | Estado |
|---|---:|---|---|---|
| E01 | P1 | `core/src/job.cpp`, `audio.cpp`, `mux.cpp`: cancelamento é verificado entre etapas, mas não é propagado efetivamente pelos loops longos de sincronização de áudio e mux; callback de progresso do decode não usa o retorno como cancelamento. | alto / alto / alto | demonstrado estaticamente; latência não medida |
| E02 | P1 | `audio.cpp`, `wav.cpp`: PCM integral em memória, buffers intermediários e cópias; configuração `lowMemory` é lida/serializada, mas não chega a controlar o processamento do core. | alto / alto / médio | demonstrado; pico real depende do material |
| E03 | P1 | `audio.cpp`, `mux.cpp`: loops encerram com retorno negativo de `av_read_frame` sem separar `AVERROR_EOF` de erro; há caminhos que continuam flush/trailer. | alto / médio / alto | tratamento demonstrável; falha real requer erro de I/O/demux |
| E04 | P1 | `job.cpp` prepara o mux com `config.overwrite || true`, que sempre vale `true`; há verificação anterior de destino, mas uma disputa durante o job pode sobrescrever destino novo. | muito alto / baixo / muito alto | demonstrado; perda depende de corrida de caminho |
| E05 | P1 | `main.rs::generate_preview`: preview usa `spawn_blocking` sem ser contado no limite de workers de jobs; previews podem disputar CPU/RAM/I/O com jobs. | alto / médio / médio | demonstrado no desenho; degradação a medir |
| E06 | P1 | `main.rs::resume_job`: adiciona ID ao conjunto `running`; erro em `job_resume`/join retorna antes de remover ID. A UI da fila dispara a ação sem catch local. | alto / baixo / alto | demonstrado no fluxo |
| E07 | P1 | `new-job.tsx::engineAction`: define estado global de busy, mas botões de início não estão desabilitados por esse estado; submissões repetidas podem criar jobs duplicados. | alto / baixo / médio | demonstrado no fluxo |
| E08 | P1 | `scene.cpp`, `visual.cpp`, `grab.cpp`: frames de matching são retidos em coleções; decoders FFmpeg usam `thread_count=0`; jobs paralelos podem multiplicar threads e footprint. | alto / médio / médio | retenção/threads demonstradas; oversubscription é hipótese |
| E09 | P2 | `state.tsx::refreshJobs` e `diagnostics.tsx::loadStatus`: polling por intervalo e eventos podem sobrepor chamadas; respostas antigas podem substituir estado mais novo. | médio/alto / baixo / médio | risco de corrida demonstrável; não reproduzido em runtime |
| E10 | P2 | `new-job.tsx::inspect`: respostas de probe não verificam se o caminho ainda selecionado é o mesmo da requisição; probe anterior pode preencher metadados do arquivo antigo. | alto / baixo / médio | demonstrável no fluxo assíncrono |
| E11 | P2 | `main.tsx`: diálogo declara `aria-modal`, mas não se observa ciclo de foco completo (mover, prender e restaurar foco). | médio / baixo / médio | lacuna de acessibilidade |
| E12 | P2 | `diagnostics.tsx`: linhas clicáveis usam `tabIndex` sem semântica de botão; uma timeline com controles interativos é marcada `role="img"`; segmentos não têm ativação consistente por teclado. | médio/alto / médio / médio | demonstrado no markup/handlers |
| E13 | P2 | `diagnostics.tsx`, tabelas de fila: muitos campos sem wrapper/estratégia adaptativa; navegação responsiva em janela estreita não foi validada. | médio / médio / baixo | lacuna de validação |
| E14 | P1 | `store.cpp::open`: se criação do schema falhar, `g_db/g_path` permanecem configurados; outra abertura do mesmo path pode tomar atalho e retornar sucesso. `job.cpp::run_batch` ignora falha de open e `save_row` descarta erro de upsert. | alto / médio / alto | defeito de persistência confirmado estaticamente; falha de schema requer cenário específico |
| E15 | P1 | Fronteira C ABI/C++/Rust: caminho revisado tem `guarded` para capturar exceções e bridge libera string nativa após parse; ainda é necessário validar todas as exports e entradas adversariais. | alto / médio / médio | defesa parcial observada; cobertura de falha não demonstrada |
| E16 | P1 | `job.cpp`/helpers de caminho: criação de diretórios e conversão Unicode devem verificar erros intermediários; exercitar UNC, Unicode e ACLs. | alto / baixo/médio / médio | hipótese/necessita teste direcionado |
| E17 | P1 | Temporários são limpos em rotas normais conhecidas, mas não há prova de 100% em crash/force-kill nem reconciliação de órfãos confirmada. | alto / médio / alto | meta não comprovada |
| E18 | P1 | Batch 100+: evidência existente é funcional e de poucos casos; não prova execução real de 100 jobs, estabilidade, handles ou RAM sustentada. | alto / médio / médio | lacuna de validação |
| E19 | P1 | WebView2: specs registram que player dentro do runtime não foi exercitado; testes por CLI não provam abrir, seek, troca de faixa e encerramento do proxy no app. | alto / médio / médio | lacuna documentada |
| E20 | P2 | `storage.ts`: preferências/projetos/fila em `localStorage`; faltam cenários publicados de schema antigo, JSON inválido, quota, volume alto e migração. | médio / baixo/médio / médio | lacuna |
| E21 | P2 | Layout: DPI/escala 125–200%, janela mínima, leitores de tela, teclado sem mouse, contraste e foco não têm evidência suficiente. | médio / médio / baixo | lacuna de validação |
| E22 | P2 | Fila agora tem menu kebab e feedback de preview/progresso conforme transcript; regressão de teclado, foco, fechamento por Escape e navegação de menu precisam de critério explícito. | médio / baixo / baixo | mudança recente, validação incompleta |
| E23 | P1 | Progresso de job/preview é atualizado via arquivos e polling; cadência de 400 ms do scheduler não prova latência de ponta a ponta ou atualização uniforme na UI sob carga. | médio/alto / médio / médio | meta não medida |
| E24 | P1 | Remux/copy preserva payload quando compatível; AAC/AC3, filtros e conversões implicam recodificação. FFmpeg/libavformat não tem semântica integralmente idêntica a MKVToolNix em todos os metadados/attachments. | alto / alto / alto | limites funcionais e de qualidade |
| E25 | P2 | README e transcript/spec divergem na descrição do estado implementado. Isso cria risco de instruir incorretamente a próxima IA e de release. | médio / baixo / médio | conflito documental observado |
| E26 | P1 | `run_batch` percorre itens sequencialmente; registros citam poucos episódios reais. Não comprova batch de 100, restart sob carga ou concorrência máxima. | alto / médio / médio | lacuna de carga documentada |

## Recomendações condicionadas à medição

1. Não ajustar número de jobs, thread count ou caching com base somente em CPU nominal.
2. Medir decode, matching, áudio, mux, preview, persistência e publicação separadamente.
3. Manter invariantes de qualidade: copy sempre que semanticamente possível, bitstream/payload igual quando esperado, sem publicação após erro/cancelamento.
4. Agrupar E09/E10 como consistência assíncrona da UI no plano; manter IDs distintos para poder validar chamadas/pontos separados.
