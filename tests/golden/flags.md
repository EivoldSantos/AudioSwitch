# Inventario de flags do oraculo (gerado)

Gerado por `tests/characterization/inventory_flags.py` a partir dos parsers reais. Nao edite a mao.

## AVSync.py

| Flag | Tipo | Padrao | Grupo | Descricao |
|---|---|---|---|---|
| `ref_video` | store |  | positional arguments | Path to the Reference video file (e.g., original language version). |
| `foreign_video` | store |  | positional arguments | Path to the Foreign video file (e.g., translated language version to be synced). |
| `output_video` | store |  | positional arguments | Path for the final muxed video file including reference video, reference audio, and synced foreign audio. |
| `--output_audio` | store |  | options | Optional: Path to save the synchronized audio as WAV file. If not specified, a temporary file will be used and deleted after muxing. |
| `--output_csv` | store |  | options | Optional: Path to save segment timing information in a CSV file. By default, no CSV is generated. |
| `--no_subtitles` | true | `False` | options | Skip subtitle synchronization (enabled by default) |
| `--qc_output_dir` | store |  | options | Optional: Directory to save side-by-side QC images. By default, no QC images are generated. |
| `--scene_threshold` | float | `0.25` | Image Pairing Parameters | FFmpeg scene change detection threshold (0.0-1.0). Lower values detect more changes. (Default: 0.25) |
| `--match_threshold` | float | `0.7` | Image Pairing Parameters | OpenCV template matching score threshold (0.0-1.0) for considering frames a match. (Default: 0.7) |
| `--similarity_threshold` | int | `4` | Image Pairing Parameters | Perceptual hash (pHash) difference threshold for filtering similar reference frames. Lower values mean stricter filtering. Use -1 to disable. (Default: 4) |
| `--force_sync_points` | str |  | Image Pairing Parameters | Force sync points at specific timestamps where auto-detection fails. Format: 'HH:MM:SS:MS>HH:MM:SS:MS,HH:MM:SS:MS>HH:MM:SS:MS,...' Example: '00:00:10:500>00:00:10:800,00:02:00:300>00:02:01:000' creates sync points at ref 10.5s->foreign 10.8s and ref 120.3s->foreign 121.0s. These bypass scene detection and are guaranteed sync points. |
| `--force_sync_only` | true | `False` | Image Pairing Parameters | Use only --force_sync_points as visual anchors: skip automatic scene pairing and its cache. Uniform sampling still runs if enabled. |
| `--use_precise_sync` | true | `False` | Image Pairing Parameters | Score every foreign scene frame inside the search window and keep the best match, instead of anchor-and-follow. Slower on long videos; can be more accurate when many shots look alike. |
| `--match_keep_aspect` | true | `False` | Image Pairing Parameters | Resize frames to a fixed height (keeping aspect ratio) for matching, instead of a fixed 640x360. Use when the reference and foreign videos have different aspect ratios (e.g. cropped 4:3 dub vs 16:9 HD). |
| `--uniform_sample_interval` | float | `0.0` | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Enable uniform sampling: one extra ref frame every SECONDS across the whole content range, matched to the foreign video to add anchors that scene detection missed. Recommended: 60-120s for typical episodes. 0 = disabled (default). |
| `--uniform_ref_aspect_ratio` | str |  | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Force aspect ratio for the REFERENCE video's uniform sample frames (e.g., '4:3', '16:9'). Pads with black bars as needed. Use when ref has letterboxing or is a different source than foreign. (Default: none) |
| `--uniform_foreign_aspect_ratio` | str |  | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Force aspect ratio for the FOREIGN video's uniform sample frames (e.g., '4:3', '16:9'). Pads with black bars as needed. Use when foreign has different encoding/AR than ref. (Default: none) |
| `--uniform_crop_center` | float | `0.7` | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Fraction of the frame centre to use for template matching (0.0-1.0). Crops out edges/logos before matching. (Default: 0.7) |
| `--uniform_match_threshold` | float | `0.7` | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Template match score threshold for uniform samples (0.0-1.0). Uniform frames often need a slightly lower threshold than scene frames due to smaller crop area. (Default: 0.7) |
| `--uniform_min_variance` | float | `150.0` | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Minimum pixel variance for a sample frame to be considered non-blank. (Default: 150.0) |
| `--uniform_min_blur` | float | `40.0` | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Minimum Laplacian variance for blur rejection. Frames below this are too blurry to match reliably. (Default: 40.0) |
| `--uniform_min_edges` | int | `300` | Uniform Sampling Parameters (Full-Timeline Anchor Fill) | Minimum Canny edge pixel count. Frames with fewer edges lack sufficient detail for matching. (Default: 300) |
| `--ref_lang` | store | `eng` | Audio Processing Parameters | Reference audio language code (3-letter ISO 639-2/T) for stream selection. (Default: eng) |
| `--foreign_lang` | store | `foreign` | Audio Processing Parameters | Foreign audio language code (3-letter ISO 639-2/T, e.g., hin, jpn, spa). REQUIRED for proper metadata tagging. If not provided or invalid, you will be prompted. (Default: foreign) |
| `--db_threshold` | float | `-40.0` | Audio Processing Parameters | Audio detection threshold (dBFS) to find start/end of content. (Default: -40.0) |
| `--min_segment_duration` | float | `5.0` | Audio Processing Parameters | Minimum duration (seconds) for a reference audio segment to be kept during anchor filtering. (Default: 5.0) |
| `--first_segment_adjust` | float | `0.0` | Audio Processing Parameters | Adjustment in milliseconds for the FIRST segment. Positive = add padding at start, Negative = trim from start. Applied BEFORE atempo processing (Default: 0.0ms). |
| `--last_segment_adjust` | float | `0.0` | Audio Processing Parameters | Adjustment in milliseconds for the LAST segment. Positive = add padding at end, Negative = trim from end. Applied BEFORE atempo processing (Default: 0.0ms). |
| `--ref_stream_idx` | int |  | Audio Processing Parameters | Force specific *absolute* audio stream index for reference video (e.g., 1, 2, ...). Overrides --ref_lang. |
| `--foreign_stream_idx` | int |  | Audio Processing Parameters | Force specific *absolute* audio stream index for foreign video. Overrides --foreign_lang. |
| `--foreign_tracks` | str |  | Audio Processing Parameters | Which foreign audio tracks to sync and include in output. Options: 'primary' (just the main track, default behavior), 'all' (sync all audio tracks from foreign video), or comma-separated absolute stream indices (e.g., '1,2,3'). In interactive mode without this flag, you will be prompted to choose. |
| `--auto_detect` | true | `False` | Audio Processing Parameters | Skip audio stream selection prompts and use auto-detection. |
| `--mux_foreign_codec` | store | `aac` | Muxing Parameters | Audio codec for the synced foreign track in the muxed output (e.g., 'aac', 'ac3', 'copy'). (Default: aac) |
| `--mux_foreign_bitrate` | store | `192k` | Muxing Parameters | Audio bitrate for the synced foreign track if re-encoding (e.g., '192k', '320k'). (Default: 192k) |
| `--clean_track_names` | true | `False` | Muxing Parameters | After muxing, clear the title/name tag on every audio and subtitle track so players show 'Track N - Language'. Off by default because it also clears titles on the reference video's original tracks. |
| `--extract_synced_audio` | true | `False` | Post-Mux Extraction | Also save the synced foreign audio track(s) as separate files next to the output (<name>.<lang>.<ext>). |
| `--extract_synced_subtitles` | true | `False` | Post-Mux Extraction | Also save the synced subtitle track(s) as separate files next to the output. |
| `--delete_output_after_extract` | true | `False` | Post-Mux Extraction | Delete the muxed output video after a successful extraction (keeps only the extracted files). Requires --extract_synced_audio and/or --extract_synced_subtitles. |
| `--use-cache` | true | `True` | Caching Parameters | Use checkpoint cache for faster iterations (default: enabled) |
| `--no-cache` | false | `True` | Caching Parameters | Disable checkpoint caching |
| `--low-memory` | true | `False` | Memory and Performance | Smaller frame cache (64 MB instead of 512 MB) and at most 2 FFmpeg/OpenCV threads. For very large sources on machines with little RAM. |
| `--max-workers` | int | `0` | Memory and Performance | Cap FFmpeg/OpenCV threads at N (default: 0 = let the tools decide). |
| `--verbose`, `-v` | true | `False` | Logging Parameters | Show detailed output on console (default: minimal with progress bar) |
| `--show-warnings` | true | `False` | Logging Parameters | Show warning messages on console (default: suppressed for clean progress) |
| `--log-file` | str |  | Logging Parameters | Custom log file path. Default: <output_name>_avsync.log |
| `--no-log` | true | `False` | Logging Parameters | Disable file logging (console only) |

## AVSync_batch.py

| Flag | Tipo | Padrao | Grupo | Descricao |
|---|---|---|---|---|
| `ref_dir` | store |  | positional arguments | The input directory containing the reference video files. |
| `foreign_dir` | store |  | positional arguments | The input directory containing the foreign video files. |
| `output_dir` | store |  | positional arguments | The directory where the final muxed video files will be saved. |
| `--engine` | store |  | options | Path to the engine script. Default: 'AVSync.py' next to this batch script (or in the current folder). |
| `--overwrite` | true | `False` | options | Force the script to re-process and overwrite files that already exist in the output directory. Default is to skip them. |

