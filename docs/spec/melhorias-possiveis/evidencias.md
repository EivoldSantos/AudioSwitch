# Evidências e limites desta revisão

## Fontes

- **Código:** commit `1387520` mais as alterações locais existentes no momento da revisão (entre elas `apps/desktop/src-tauri/tauri.conf.json`, `package.json`, `i18n.ts` e `licenses.tsx`). Arquivos lidos integralmente ou nos trechos citados:
  - Core: `core/src/job.cpp`, `job_api.cpp`, `store.cpp`, `audio.cpp`, `wav.cpp`, `cache.cpp`, `mux.cpp`, `mux_api.cpp`, `commit.cpp`, `scene.cpp`, `visual.cpp`, `uniform.cpp`, `grab.cpp`, `config.cpp`, `pairing.cpp`, `subtitles.cpp`, `preview_select.hpp`, `json_util.hpp` e `core/CMakeLists.txt`.
  - Ponte: `core-bridge/src/lib.rs`.
  - Desktop: `apps/desktop/src-tauri/src/main.rs`, `tauri.conf.json` e `capabilities/default.json`.
  - UI: `apps/desktop/src/state.tsx`, `storage.ts`, `types.ts`, `widgets.tsx`, `main.tsx`, `style.css` e `screens/*.tsx`.
  - Testes: `core/tests/jobs_tests.cpp`.
- **Especificação:** `docs/spec/15-sequencia-de-implementacao.md`, com os números de paridade (linhas 61, 73, 90 e 93), a decisão de serializar o mux (linha 18), o escopo do probe Unicode (linha 33) e a pendência do player no WebView2 (linha 144).
- **Contraste:** razões calculadas pela fórmula de luminância relativa da WCAG sobre as cores de `style.css`.

Toda afirmação de defeito nos documentos de auditoria cita arquivo e linha. Os números de linha referem-se à árvore descrita acima e mudam com edições futuras; a função citada é a referência estável.

## O que foi retirado das fontes da versão anterior

A versão anterior citava um transcript externo, "relatórios independentes" e um subagente de UI como fontes de achados. Esta revisão não usa nenhuma afirmação que dependa apenas dessas fontes: cada achado foi refeito contra o código. Afirmações que não se confirmaram foram corrigidas ou removidas (ver a seção "Removidos" em [achados.md](achados.md)). Dois exemplos que mudam decisões:

- "Os temporários são limpos nas rotas normais" é falso; ver MTR-01.
- "O decode de áudio não aborta no cancelamento" é falso; `extract_audio` consulta o cancelamento a cada pacote. O problema real está nas outras etapas (MTR-05).

## Resultados numéricos já registrados

Copiados da especificação, sem nova execução: 37 casos de áudio a até 5 ms do oráculo; 12 limites WAV com amostras idênticas; 71 streams de legenda; 34 CSVs de segmentos; 36 casos de âncoras; mux com capítulos, anexo com SHA-256 igual e teste de reentrância serializada. Valem para as fixtures, não para codecs, tamanhos ou combinações não testados.

## O que não foi executado

- Nenhum build, teste, benchmark, profiling ou teste de estresse.
- Nenhuma execução do app, do WebView2 ou de leitor de tela.
- Nenhuma reprodução dos defeitos. A classificação "defeito" significa que o caminho de código foi lido e o resultado decorre dele sem suposições externas; "defeito provável" e "hipótese" estão marcados como tais.

## Limites por achado

| Item | Limite | Como fechar |
|---|---|---|
| MTR-07 / E16 | O comportamento de `std::ofstream(const char*)` com UTF-8 no MSVC depende do locale do CRT e da página de código; está classificado como defeito provável | Teste de integração com caminho acentuado descrito no item |
| MTR-08 / E38 | Bytes lidos estimados pelo número de passes, sem contar cache do SO | Contadores de I/O por etapa (`benchmarks.md`) |
| MTR-09 / E08 | Custo do PNG por quadro e excesso de threads não medidos | Perfil por subetapa |
| UX-13 / E48 | Re-renderização inferida da estrutura do estado; impacto não medido | React Profiler e traço do WebView2 |
| UX-14 / E19 | Sobreposição de clipes por `+0,2 s` (`mux.cpp:1003`) pode gerar DTS não monotônico; não verificado | `ffprobe -show_packets` na montagem |
| ST-10 / E18 | Lote de 100 nunca executado | Roteiro de ST-10 |

## Severidade

P0 é risco de integridade de dados ou de recursos em todo job com a configuração padrão e bloqueia otimizações e release até estar corrigido e verificado. P1 é defeito com impacto direto no resultado ou na operação; P2, defeito de qualidade, desempenho ou acessibilidade com contorno; P3, robustez sem impacto observado. Prioridade não significa implementação: nada foi implementado nesta etapa, e a fase 7 está fora do escopo.
