"""Matriz de casos de caracterizacao do AVSync Python (fase 1).

Placeholders em `runs`: {ref} {foreign} {out} {dir} {fx} (raiz das fixtures).
`env`: "mkv" = ffmpeg + MKVToolNix no PATH; "nomkv" = so ffmpeg; "none" = nenhuma ferramenta.
`stdin`: "null" = stdin vazio (sem TTY).
`pre`: acao preparatoria nomeada, tratada em run_baseline.py.
"""
from __future__ import annotations

from dataclasses import dataclass, field


@dataclass
class Case:
    id: str
    group: str
    why: str
    runs: list[list[str]]
    ref: str = "ref.mkv"
    foreign: str = "foreign_offset.mkv"
    out: str = "out.mkv"
    env: str = "mkv"
    pre: str | None = None
    expect_exit: int | None = None
    tags: list[str] = field(default_factory=list)


BASE = ["{ref}", "{foreign}", "{out}", "--auto_detect", "--foreign_lang", "por",
        "--log-file", "{dir}/run.log", "--output_csv", "{dir}/segments.csv", "-v"]


def sync(*extra: str) -> list[str]:
    return BASE + list(extra)


CASES: list[Case] = [
    # --- Sincronismo e matching ---
    Case("sync_offset", "sync", "Atraso fixo de 2.0 s; caso de referencia com todos os artefatos",
         [sync("--output_audio", "{dir}/synced.wav", "--qc_output_dir", "{dir}/qc")]),
    Case("sync_offset_nomkv", "sync", "Mesmo caso sem MKVToolNix: rota de fallback do ffmpeg",
         [sync("--output_audio", "{dir}/synced.wav")], env="nomkv"),
    Case("sync_offset_nomkv_plain", "sync",
         "Fallback do ffmpeg com referencia sem anexo: caminho feliz do fallback",
         [sync("--output_audio", "{dir}/synced.wav")], ref="ref_plain.mkv", env="nomkv"),
    Case("sync_drift", "sync", "Deriva de 1% mais intro de 1.5 s", [sync()], foreign="foreign_drift.mkv"),
    Case("sync_cut", "sync", "Corte de 6 s no meio mais intro de 1.0 s", [sync()], foreign="foreign_cut.mkv"),
    Case("sync_precise", "sync", "Matching preciso (--use_precise_sync)", [sync("--use_precise_sync")]),
    Case("sync_keep_aspect", "sync", "Resize por altura (--match_keep_aspect)", [sync("--match_keep_aspect")]),
    Case("sync_similarity_off", "sync", "pHash desativado (--similarity_threshold -1)",
         [sync("--similarity_threshold", "-1")]),
    Case("sync_scene_threshold", "sync", "Limiar de cena alto: menos candidatos",
         [sync("--scene_threshold", "0.6", "--match_threshold", "0.9")]),
    Case("sync_min_segment", "sync", "Segmento minimo grande descarta ancoras",
         [sync("--min_segment_duration", "15")]),
    Case("sync_db_threshold", "sync", "Limiar de dB diferente para limites de audio",
         [sync("--db_threshold", "-30")]),
    Case("sync_first_last_adjust", "sync", "Ajuste de primeiro e ultimo segmento",
         [sync("--first_segment_adjust", "500", "--last_segment_adjust", "-200")]),
    Case("sync_low_memory", "sync", "Baixa memoria e 2 workers: decisoes devem coincidir com sync_offset",
         [sync("--low-memory", "--max-workers", "2")]),
    # --- Pontos forcados e amostragem uniforme ---
    Case("force_points_merged", "force", "Ponto forcado novo (15 s) somado a deteccao automatica",
         [sync("--force_sync_points", "00:00:15:000>00:00:17:000")]),
    Case("force_points_duplicate_anchor", "force",
         "Legado: ponto forcado coincide com ancora detectada, gera segmento de 0 s e aborta",
         [sync("--force_sync_points", "00:00:12:000>00:00:14:000,00:00:30:000>00:00:32:000")], expect_exit=1),
    Case("force_only", "force", "Somente pontos forcados",
         [sync("--force_sync_only", "--force_sync_points",
               "00:00:06:000>00:00:08:000,00:00:30:000>00:00:32:000")]),
    Case("uniform_10s", "uniform", "Amostragem uniforme a cada 10 s: intervalos e ancoras geradas",
         [sync("--uniform_sample_interval", "10")]),
    Case("uniform_aspect", "uniform", "Amostragem uniforme com aspect e recorte central explicitos",
         [sync("--uniform_sample_interval", "15", "--uniform_ref_aspect_ratio", "16:9",
               "--uniform_foreign_aspect_ratio", "16:9", "--uniform_crop_center", "0.6",
               "--uniform_match_threshold", "0.6", "--uniform_min_variance", "50",
               "--uniform_min_blur", "20", "--uniform_min_edges", "100")]),
    Case("uniform_cut", "uniform", "Amostragem uniforme sobre o video com corte",
         [sync("--uniform_sample_interval", "8")], foreign="foreign_cut.mkv"),
    # --- Faixas e idiomas ---
    Case("tracks_all", "tracks", "Todas as faixas estrangeiras", [sync("--foreign_tracks", "all")]),
    Case("tracks_primary", "tracks", "Somente a faixa primaria", [sync("--foreign_tracks", "primary")]),
    Case("tracks_indices", "tracks", "Indices explicitos, um valido e um ausente",
         [sync("--foreign_tracks", "2,9")]),
    Case("stream_idx_explicit", "tracks", "Indices absolutos de ref e estrangeira",
         [["{ref}", "{foreign}", "{out}", "--auto_detect", "--ref_stream_idx", "1", "--foreign_stream_idx", "2",
           "--foreign_lang", "spa", "--log-file", "{dir}/run.log", "--output_csv", "{dir}/segments.csv", "-v"]]),
    Case("lang_not_found", "tracks", "Idioma de referencia ausente: fallback da politica de selecao",
         [sync("--ref_lang", "jpn")]),
    # --- Legendas, mux e extracao ---
    Case("no_subtitles", "mux", "Sem sincronizacao de legendas", [sync("--no_subtitles")]),
    Case("mux_codec_copy", "mux", "Codec de audio copy no mux", [sync("--mux_foreign_codec", "copy")]),
    Case("mux_ac3", "mux", "Codec ac3 com bitrate", [sync("--mux_foreign_codec", "ac3", "--mux_foreign_bitrate", "256k")]),
    Case("mux_mp4_output", "mux", "Saida .mp4 (contêiner nao MKV)", [sync()], out="out.mp4"),
    Case("mux_mp4_output_plain", "mux", "Saida .mp4 com referencia sem anexo: legendas SRT nao cabem em MP4",
         [sync()], ref="ref_plain.mkv", out="out.mp4"),
    Case("mux_mp4_no_subtitles", "mux", "Saida .mp4 sem legendas: rota nao MKV que funciona",
         [sync("--no_subtitles")], ref="ref_plain.mkv", out="out.mp4"),
    Case("clean_track_names_nomkv_plain", "mux", "Limpeza de nomes sem MKVToolNix, referencia sem anexo",
         [sync("--clean_track_names")], ref="ref_plain.mkv", env="nomkv"),
    Case("clean_track_names", "mux", "Limpeza de nomes com mkvpropedit", [sync("--clean_track_names")]),
    Case("clean_track_names_nomkv", "mux", "Limpeza de nomes sem MKVToolNix", [sync("--clean_track_names")],
         env="nomkv"),
    Case("extract_audio_subs", "mux", "Extracao de audio e legendas sincronizados",
         [sync("--extract_synced_audio", "--extract_synced_subtitles")]),
    Case("extract_delete_output", "mux", "Extracao e remocao da saida",
         [sync("--extract_synced_audio", "--extract_synced_subtitles", "--delete_output_after_extract")]),
    # --- Cache ---
    Case("cache_miss_hit_qc", "cache", "Primeira rodada grava cache, segunda usa e pede QC",
         [sync("--qc_output_dir", "{dir}/qc1"), sync("--qc_output_dir", "{dir}/qc2")]),
    Case("cache_disabled", "cache", "Cache desativado", [sync("--no-cache")]),
    # --- Caminhos e saida existente ---
    Case("unicode_paths", "paths", "Entradas e saida em caminho com Unicode e espacos",
         [["{fx}/v\u00eddeos \u00f1and\u00fa/refer\u00eancia.mkv", "{fx}/v\u00eddeos \u00f1and\u00fa/dublagem \u00e1udio.mkv",
           "{dir}/sa\u00edda \u00e7.mkv", "--auto_detect", "--foreign_lang", "por",
           "--log-file", "{dir}/run.log", "--output_csv", "{dir}/segments.csv", "-v"]]),
    Case("existing_output", "paths", "Saida ja existente e sobrescrita", [sync()], pre="existing_output"),
    # --- Erros e CLI ---
    Case("err_missing_ref", "errors", "Referencia inexistente",
         [["{dir}/nao_existe.mkv", "{foreign}", "{out}", "--auto_detect", "--foreign_lang", "por",
           "--log-file", "{dir}/run.log"]], expect_exit=1),
    Case("err_no_ffmpeg", "errors", "Sem ffmpeg/ffprobe no PATH", [sync()], env="none", expect_exit=1),
    Case("err_force_only_without_points", "errors", "force_sync_only sem pontos validos (argparse)",
         [["{ref}", "{foreign}", "{out}", "--force_sync_only"]], expect_exit=2),
    Case("err_delete_without_extract", "errors", "delete_output_after_extract sem extracao",
         [["{ref}", "{foreign}", "{out}", "--delete_output_after_extract"]], expect_exit=2),
    Case("err_negative_workers", "errors", "max-workers negativo",
         [["{ref}", "{foreign}", "{out}", "--max-workers", "-1"]], expect_exit=2),
    Case("err_missing_positionals", "errors", "Argumentos posicionais ausentes", [["{ref}"]], expect_exit=2),
    Case("err_no_tty_no_autodetect", "errors", "Sem TTY e sem --auto_detect: prompt interativo",
         [["{ref}", "{foreign}", "{out}", "--foreign_lang", "por", "--log-file", "{dir}/run.log"]]),
    Case("err_invalid_lang", "errors", "Codigo de idioma estrangeiro invalido com auto_detect",
         [["{ref}", "{foreign}", "{out}", "--auto_detect", "--foreign_lang", "x1",
           "--foreign_stream_idx", "1", "--log-file", "{dir}/run.log"]]),
    Case("err_db_threshold_above_signal", "errors", "Limiar de dB acima do sinal: sem limites de audio",
         [sync("--db_threshold", "-10")], expect_exit=1),
    Case("err_foreign_tracks_none_valid", "errors", "foreign_tracks sem indices validos",
         [sync("--foreign_tracks", "7,8")], expect_exit=1),
    Case("err_unwritable_qc", "errors", "Diretorio QC sob arquivo existente",
         [sync("--qc_output_dir", "{dir}/blocker/qc")], pre="qc_blocked"),
]

BY_ID = {case.id: case for case in CASES}
assert len(BY_ID) == len(CASES), "ids duplicados"
