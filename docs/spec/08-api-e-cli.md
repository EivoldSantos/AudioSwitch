# API nativa e compatibilidade da CLI

## ABI

O header público começa com `as_probe_media(const char*)` e `as_string_free(char*)`. A evolução usa handles opacos de engine e job. Chamadores Rust convertem UTF-8, capturam o retorno e liberam com a função do core. O core define quais operações aceitam handles nulos, rejeita versões incompatíveis e captura exceções na fronteira.

| Grupo | Operações alvo |
|---|---|
| Engine | criar, destruir, obter capacidades, consultar versão |
| Projeto | validar configuração e devolver a versão normalizada |
| Job | criar, iniciar, consultar estado, pausar, retomar, cancelar, repetir |
| Revisão | listar, adicionar, editar e remover âncoras, recalcular e aprovar revisão |
| Artefatos | gerar preview, consultar disponibilidade e exportar relatórios |

Default de projeto: retornos estruturados contêm `schemaVersion`, `ok` e dados ou erro com `code`, `message` e contexto quando disponível. Mantenha o formato v1 do probe já entregue. A camada Rust valida presença e tipos dos campos usados pela UI. Novos campos opcionais são aditivos; alteração incompatível requer nova versão.

## Eventos

- Campos mínimos para jobs: ID, revisão, sequência monotônica por job, timestamp, tipo e estágio. Inclua progresso quando mensurável, severidade, código e payload tipado.
- Tipos necessários: mudança de estado, progresso, diagnóstico, aviso, erro e artefato disponível. A UI aceita progresso indeterminado quando o total não é conhecido.
- Default de projeto: UI reobtém snapshot ao conectar e ignora eventos antigos já aplicados. A leitura corrente do estado prevalece sobre mensagens atrasadas. Publicação bloqueante nunca roda na thread visual.

## Inventário da CLI legada

Comando de sync preserva `ref_video foreign_video output_video`. Batch preserva `ref_dir foreign_dir output_dir`. O comando novo `probe <media-file>` permanece disponível.

| Grupo | Flags que precisam de mapa de compatibilidade |
|---|---|
| Artefatos | `--output_audio`, `--output_csv`, `--qc_output_dir`, `--no_subtitles` |
| Matching | `--scene_threshold`, `--match_threshold`, `--similarity_threshold`, `--force_sync_points`, `--force_sync_only`, `--use_precise_sync`, `--match_keep_aspect` |
| Uniforme | `--uniform_sample_interval`, `--uniform_ref_aspect_ratio`, `--uniform_foreign_aspect_ratio`, `--uniform_crop_center`, `--uniform_match_threshold`, `--uniform_min_variance`, `--uniform_min_blur`, `--uniform_min_edges` |
| Faixas e áudio | `--ref_lang`, `--foreign_lang`, `--db_threshold`, `--min_segment_duration`, `--first_segment_adjust`, `--last_segment_adjust`, `--ref_stream_idx`, `--foreign_stream_idx`, `--foreign_tracks`, `--auto_detect` |
| Mux e extração | `--mux_foreign_codec`, `--mux_foreign_bitrate`, `--clean_track_names`, `--extract_synced_audio`, `--extract_synced_subtitles`, `--delete_output_after_extract` |
| Execução | `--use-cache`, `--no-cache`, `--low-memory`, `--max-workers`, `--verbose`, `-v`, `--show-warnings`, `--log-file`, `--no-log` |
| Batch | `--overwrite` e encaminhamento dos parâmetros do engine. `--engine` deixa de iniciar caminho Python. Na compatibilidade, reconheça a flag antiga e informe como migrar |

Converta flags em um único `JobConfig`, compartilhado com a UI. Escreva log humano no canal de diagnóstico e mantenha stdout livre para JSON quando o modo estruturado for selecionado. Preserve 0/1/2 do probe atual para sucesso/falha/uso inválido. Para sync e lote, congele códigos do legado com testes antes de documentar equivalência.

Aceite com caminho Unicode, ausência de TTY, idioma ambíguo, flags inválidas e entradas que geram fallback. Não dependa de shell para interpretar caminhos.
