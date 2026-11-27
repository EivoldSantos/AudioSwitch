use std::io::Read;
use std::path::PathBuf;
use std::process::ExitCode;

const USAGE: &str = "Usage:
  audioswitch-cli probe <media-file>
  audioswitch-cli sync <ref> <foreign> <output> [flags]
  audioswitch-cli batch <ref_dir> <foreign_dir> <output_dir> [flags]
  audioswitch-cli job <request.json|->
  audioswitch-cli job-resume <request.json|->
  audioswitch-cli job-list <request.json|->
  audioswitch-cli job-control <request.json|->
  audioswitch-cli job-save <request.json|->
  audioswitch-cli job-enqueue <request.json|->
  audioswitch-cli batch-scan <request.json|->
  audioswitch-cli store-open <request.json|->
  audioswitch-cli job-status <request.json|->
  audioswitch-cli preview <request.json|->
  audioswitch-cli segments <request.json|->
  audioswitch-cli validate-anchors <request.json|->
  audioswitch-cli force-points <spec>
  audioswitch-cli find-anchors <request.json|->
  audioswitch-cli scene-frames <request.json|->
  audioswitch-cli uniform-samples <request.json|->
  audioswitch-cli grab-frame <request.json|->
  audioswitch-cli remap-subtitles <request.json|->
  audioswitch-cli audio-bounds <request.json|->
  audioswitch-cli select-tracks <request.json|->
  audioswitch-cli extract-audio <request.json|->
  audioswitch-cli sync-audio <request.json|->
  audioswitch-cli extract-subtitles <request.json|->
  audioswitch-cli mux <request.json|->
  audioswitch-cli publish <request.json|->
  audioswitch-cli extract-synced <request.json|->
  audioswitch-cli hw-info [--json]
  audioswitch-cli hw-test [--json]";

const ENGINE_MIGRATE: &str =
    "--engine is ignored. AudioSwitch no longer launches a Python engine; remove the flag.";

/// Reads a request file, or stdin when the argument is `-`.
fn read_request(source: &str) -> Result<String, String> {
    if source == "-" {
        let mut text = String::new();
        std::io::stdin()
            .read_to_string(&mut text)
            .map_err(|error| error.to_string())?;
        return Ok(text);
    }
    std::fs::read_to_string(source).map_err(|error| format!("{source}: {error}"))
}

fn finish(result: Result<serde_json::Value, String>) -> ExitCode {
    match result {
        Ok(value) => {
            println!("{value}");
            if value["ok"] == true {
                ExitCode::SUCCESS
            } else {
                ExitCode::FAILURE
            }
        }
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}

fn usage() -> ExitCode {
    eprintln!("{USAGE}");
    ExitCode::from(2)
}

fn take_value<'a>(flag: &str, rest: &mut std::iter::Peekable<impl Iterator<Item = &'a str>>) -> Result<&'a str, String> {
    match rest.next() {
        Some(value) if !value.starts_with('-') || value == "-" => Ok(value),
        _ => Err(format!("Flag {flag} requires a value.")),
    }
}

fn apply_flags(config: &mut serde_json::Value, flags: &[String]) -> Result<(), String> {
    let mut rest = flags.iter().map(String::as_str).peekable();
    while let Some(flag) = rest.next() {
        match flag {
            "--output_audio" => config["outputAudio"] = take_value(flag, &mut rest)?.into(),
            "--output_csv" => config["outputCsv"] = take_value(flag, &mut rest)?.into(),
            "--qc_output_dir" => config["qcDir"] = take_value(flag, &mut rest)?.into(),
            "--no_subtitles" => config["noSubtitles"] = true.into(),
            "--scene_threshold" => config["sceneThreshold"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--match_threshold" => config["matchThreshold"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--similarity_threshold" => config["similarityThreshold"] = parse_i64(take_value(flag, &mut rest)?)?,
            "--force_sync_points" => config["forceSyncPoints"] = take_value(flag, &mut rest)?.into(),
            "--force_sync_only" => config["forceSyncOnly"] = true.into(),
            "--use_precise_sync" => config["precise"] = true.into(),
            "--match_keep_aspect" => config["keepAspect"] = true.into(),
            "--uniform_sample_interval" => config["uniformInterval"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--uniform_ref_aspect_ratio" => config["uniformRefAspect"] = take_value(flag, &mut rest)?.into(),
            "--uniform_foreign_aspect_ratio" => {
                config["uniformForeignAspect"] = take_value(flag, &mut rest)?.into()
            }
            "--uniform_crop_center" => config["uniformCropCenter"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--uniform_match_threshold" => {
                config["uniformMatchThreshold"] = parse_f64(take_value(flag, &mut rest)?)?
            }
            "--uniform_min_variance" => config["uniformMinVariance"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--uniform_min_blur" => config["uniformMinBlur"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--uniform_min_edges" => config["uniformMinEdges"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--ref_lang" => config["refLang"] = take_value(flag, &mut rest)?.into(),
            "--foreign_lang" => config["foreignLang"] = take_value(flag, &mut rest)?.into(),
            "--db_threshold" => config["dbThreshold"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--min_segment_duration" => config["minSegmentDuration"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--first_segment_adjust" => config["firstSegmentAdjust"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--last_segment_adjust" => config["lastSegmentAdjust"] = parse_f64(take_value(flag, &mut rest)?)?,
            "--ref_stream_idx" => config["refStreamIdx"] = take_value(flag, &mut rest)?.into(),
            "--foreign_stream_idx" => config["foreignStreamIdx"] = take_value(flag, &mut rest)?.into(),
            "--foreign_tracks" => config["foreignTracks"] = take_value(flag, &mut rest)?.into(),
            "--auto_detect" => config["autoDetect"] = true.into(),
            "--mux_foreign_codec" => config["muxCodec"] = take_value(flag, &mut rest)?.into(),
            "--mux_foreign_bitrate" => config["muxBitrate"] = take_value(flag, &mut rest)?.into(),
            "--clean_track_names" => config["cleanTrackNames"] = true.into(),
            "--extract_synced_audio" => config["extractAudio"] = true.into(),
            "--extract_synced_subtitles" => config["extractSubtitles"] = true.into(),
            "--delete_output_after_extract" => config["deleteAfterExtract"] = true.into(),
            "--use-cache" => config["useCache"] = true.into(),
            "--no-cache" => config["useCache"] = false.into(),
            "--low-memory" => config["lowMemory"] = true.into(),
            "--max-workers" => config["maxWorkers"] = parse_i64(take_value(flag, &mut rest)?)?,
            "--overwrite" => config["overwrite"] = true.into(),
            "--db-path" => config["dbPath"] = take_value(flag, &mut rest)?.into(),
            "--work-dir" => config["workDir"] = take_value(flag, &mut rest)?.into(),
            "--job-id" => config["jobId"] = take_value(flag, &mut rest)?.into(),
            "--pause-after" => config["pauseAfter"] = take_value(flag, &mut rest)?.into(),
            "--hwaccel" => config["hwaccel"] = take_value(flag, &mut rest)?.into(),
            "--gpu" => config["gpuAdapter"] = take_value(flag, &mut rest)?.into(),
            "--gpu-sessions" => config["gpuSessions"] = parse_i64(take_value(flag, &mut rest)?)?,
            "--fast-analysis" => config["fastAnalysis"] = true.into(),
            "--require-gpu" => config["requireGpu"] = true.into(),
            "--engine" => {
                eprintln!("{ENGINE_MIGRATE}");
                if rest.peek().is_some_and(|value| !value.starts_with('-')) {
                    let _ = rest.next();
                }
            }
            "--verbose" | "-v" | "--show-warnings" | "--no-log" => {}
            "--log-file" => {
                let _ = take_value(flag, &mut rest)?;
            }
            _ => return Err(format!("Unknown flag: {flag}")),
        }
    }
    Ok(())
}

fn parse_f64(text: &str) -> Result<serde_json::Value, String> {
    text.parse::<f64>()
        .map(serde_json::Value::from)
        .map_err(|_| format!("Invalid number: {text}"))
}

fn parse_i64(text: &str) -> Result<serde_json::Value, String> {
    text.parse::<i64>()
        .map(serde_json::Value::from)
        .map_err(|_| format!("Invalid integer: {text}"))
}

fn json_command(command: &str, source: &str) -> ExitCode {
    let request = match read_request(source) {
        Ok(text) => text,
        Err(error) => {
            eprintln!("{error}");
            return ExitCode::FAILURE;
        }
    };
    finish(match command {
        "job" => audioswitch_core::job_run(&request),
        "job-resume" => audioswitch_core::job_resume(&request),
        "job-list" => audioswitch_core::job_list(&request),
        "job-control" => audioswitch_core::job_control(&request),
        "job-save" => audioswitch_core::job_save(&request),
        "job-enqueue" => audioswitch_core::job_enqueue(&request),
        "job-delete" => audioswitch_core::job_delete(&request),
        "batch-scan" => audioswitch_core::batch_scan(&request),
        "store-open" => audioswitch_core::store_open(&request),
        "job-status" => audioswitch_core::job_status(&request),
        "preview" => audioswitch_core::preview(&request),
        "segments" => audioswitch_core::segments(&request),
        "validate-anchors" => audioswitch_core::validate_anchors(&request),
        "find-anchors" => audioswitch_core::find_anchors(&request),
        "uniform-samples" => audioswitch_core::uniform_samples(&request),
        "grab-frame" => audioswitch_core::grab_frame(&request),
        "remap-subtitles" => audioswitch_core::remap_subtitles(&request),
        "audio-bounds" => audioswitch_core::audio_bounds(&request),
        "select-tracks" => audioswitch_core::select_tracks(&request),
        "extract-audio" => audioswitch_core::extract_audio(&request),
        "sync-audio" => audioswitch_core::sync_audio(&request),
        "extract-subtitles" => audioswitch_core::extract_subtitles(&request),
        "mux" => audioswitch_core::mux(&request),
        "publish" => audioswitch_core::publish(&request),
        "extract-synced" => audioswitch_core::extract_synced(&request),
        _ => audioswitch_core::scene_frames(&request),
    })
}

fn sync_or_batch(kind: &str, args: &[String]) -> ExitCode {
    if args.len() < 3 {
        return usage();
    }
    let mut config = if kind == "sync" {
        serde_json::json!({
            "kind": "single",
            "ref": args[0],
            "foreign": args[1],
            "output": args[2],
        })
    } else {
        serde_json::json!({
            "kind": "batch",
            "refDir": args[0],
            "foreignDir": args[1],
            "outputDir": args[2],
        })
    };
    if let Err(error) = apply_flags(&mut config, &args[3..]) {
        eprintln!("{error}");
        return ExitCode::from(2);
    }
    let text = config.to_string();
    if kind == "sync" {
        finish(audioswitch_core::job_run(&text))
    } else {
        finish(audioswitch_core::batch_run(&text))
    }
}

fn default_log_root() -> PathBuf {
    if let Ok(root) = std::env::var("AUDIOSWITCH_LOG_ROOT") {
        return PathBuf::from(root);
    }
    std::env::var_os("APPDATA")
        .map(|value| PathBuf::from(value).join("org.audioswitch.desktop").join("logs"))
        .unwrap_or_else(|| std::env::temp_dir().join("audioswitch-logs"))
}

fn ensure_logs() {
    let root = default_log_root();
    let _ = std::fs::create_dir_all(&root);
    let _ = audioswitch_core::log_open(
        &serde_json::json!({
            "root": root,
            "minLevel": "DEBUG",
            "retentionDays": 30
        })
        .to_string(),
    );
}

fn main() -> ExitCode {
    ensure_logs();
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    if args.is_empty() {
        return usage();
    }
    let Ok(command) = args[0].clone().into_string() else {
        eprintln!("Arguments must be valid UTF-8.");
        return ExitCode::from(2);
    };
    let Ok(rest): Result<Vec<String>, _> = args[1..].iter().cloned().map(|a| a.into_string()).collect() else {
        eprintln!("Arguments must be valid UTF-8.");
        return ExitCode::from(2);
    };
    let code = match command.as_str() {
        "hw-info" => {
            let json_flag = rest.iter().any(|item| item == "--json");
            let result = audioswitch_core::hw_info("{}");
            if json_flag {
                finish(result)
            } else {
                match result {
                    Ok(value) => {
                        if let Some(adapters) = value.get("adapters").and_then(|item| item.as_array()) {
                            if adapters.is_empty() {
                                println!("Nenhuma GPU compatível encontrada. O AudioSwitch usa a CPU normalmente.");
                            }
                            for adapter in adapters {
                                let name = adapter.get("name").and_then(|item| item.as_str()).unwrap_or("?");
                                let driver = adapter.get("driver").and_then(|item| item.as_str()).unwrap_or("");
                                let encoder = adapter
                                    .get("previewEncoder")
                                    .and_then(|item| item.as_str())
                                    .unwrap_or("");
                                println!("{name}  {driver}  preview={encoder}");
                            }
                        }
                        ExitCode::SUCCESS
                    }
                    Err(error) => {
                        eprintln!("{error}");
                        ExitCode::FAILURE
                    }
                }
            }
        }
        "hw-test" => finish(audioswitch_core::hw_redetect().and_then(|_| audioswitch_core::hw_benchmark("{}"))),
        "probe" if rest.len() == 1 => finish(audioswitch_core::probe(&rest[0])),
        "force-points" if rest.len() == 1 => finish(audioswitch_core::force_points(&rest[0])),
        "sync" => sync_or_batch("sync", &rest),
        "batch" => sync_or_batch("batch", &rest),
        "job" | "job-resume" | "job-list" | "job-control" | "job-save" | "job-enqueue" | "batch-scan"
        | "store-open" | "job-status" | "preview" | "segments" | "validate-anchors"
        | "find-anchors" | "scene-frames" | "uniform-samples" | "grab-frame" | "remap-subtitles"
        | "audio-bounds" | "select-tracks" | "extract-audio" | "sync-audio" | "extract-subtitles"
        | "mux" | "publish" | "extract-synced" if rest.len() == 1 => json_command(&command, &rest[0]),
        _ => usage(),
    };
    let _ = audioswitch_core::log_flush("{}");
    let _ = audioswitch_core::log_close("{}");
    code
}
