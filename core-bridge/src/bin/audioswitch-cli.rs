use std::io::Read;
use std::process::ExitCode;

const USAGE: &str = "Usage:\n  audioswitch-cli probe <media-file>\n  audioswitch-cli segments <request.json|->\n  audioswitch-cli validate-anchors <request.json|->\n  audioswitch-cli force-points <spec>\n  audioswitch-cli find-anchors <request.json|->\n  audioswitch-cli scene-frames <request.json|->\n  audioswitch-cli uniform-samples <request.json|->\n  audioswitch-cli grab-frame <request.json|->\n  audioswitch-cli remap-subtitles <request.json|->\n  audioswitch-cli audio-bounds <request.json|->\n  audioswitch-cli select-tracks <request.json|->\n  audioswitch-cli extract-audio <request.json|->\n  audioswitch-cli sync-audio <request.json|->\n  audioswitch-cli extract-subtitles <request.json|->\n  audioswitch-cli mux <request.json|->\n  audioswitch-cli publish <request.json|->\n  audioswitch-cli extract-synced <request.json|->";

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
            if value["ok"] == true { ExitCode::SUCCESS } else { ExitCode::FAILURE }
        }
        Err(error) => {
            eprintln!("{error}");
            ExitCode::FAILURE
        }
    }
}

fn main() -> ExitCode {
    let args: Vec<_> = std::env::args_os().skip(1).collect();
    if args.len() != 2 {
        eprintln!("{USAGE}");
        return ExitCode::from(2);
    }
    let (Some(command), Some(argument)) = (args[0].to_str(), args[1].to_str()) else {
        eprintln!("Arguments must be valid UTF-8.");
        return ExitCode::from(2);
    };
    match command {
        "probe" => finish(audioswitch_core::probe(argument)),
        "force-points" => finish(audioswitch_core::force_points(argument)),
        "segments" | "validate-anchors" | "find-anchors" | "scene-frames" | "uniform-samples"
        | "grab-frame" | "remap-subtitles" | "audio-bounds" | "select-tracks" | "extract-audio"
        | "sync-audio" | "extract-subtitles" | "mux" | "publish" | "extract-synced" => {
            let request = match read_request(argument) {
                Ok(text) => text,
                Err(error) => {
                    eprintln!("{error}");
                    return ExitCode::FAILURE;
                }
            };
            finish(match command {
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
        _ => {
            eprintln!("{USAGE}");
            ExitCode::from(2)
        }
    }
}
