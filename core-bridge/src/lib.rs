use std::ffi::{c_char, CStr, CString};

extern "C" {
    fn as_probe_media(path: *const c_char) -> *mut c_char;
    fn as_string_free(value: *mut c_char);
    fn as_compute_segments(request_json: *const c_char) -> *mut c_char;
    fn as_validate_anchors(request_json: *const c_char) -> *mut c_char;
    fn as_parse_force_points(text_utf8: *const c_char) -> *mut c_char;
    fn as_find_anchors(request_json: *const c_char) -> *mut c_char;
    fn as_scene_frames(request_json: *const c_char) -> *mut c_char;
    fn as_uniform_samples(request_json: *const c_char) -> *mut c_char;
    fn as_grab_frame(request_json: *const c_char) -> *mut c_char;
    fn as_remap_subtitles(request_json: *const c_char) -> *mut c_char;
    fn as_audio_bounds(request_json: *const c_char) -> *mut c_char;
    fn as_select_tracks(request_json: *const c_char) -> *mut c_char;
    fn as_extract_audio(request_json: *const c_char) -> *mut c_char;
    fn as_sync_audio(request_json: *const c_char) -> *mut c_char;
    fn as_extract_subtitles(request_json: *const c_char) -> *mut c_char;
    fn as_mux(request_json: *const c_char) -> *mut c_char;
    fn as_publish(request_json: *const c_char) -> *mut c_char;
    fn as_extract_synced(request_json: *const c_char) -> *mut c_char;
    fn as_job_run(request_json: *const c_char) -> *mut c_char;
    fn as_batch_scan(request_json: *const c_char) -> *mut c_char;
    fn as_batch_run(request_json: *const c_char) -> *mut c_char;
    fn as_store_open(request_json: *const c_char) -> *mut c_char;
    fn as_job_status(request_json: *const c_char) -> *mut c_char;
    fn as_job_resume(request_json: *const c_char) -> *mut c_char;
    fn as_job_list(request_json: *const c_char) -> *mut c_char;
    fn as_job_control(request_json: *const c_char) -> *mut c_char;
    fn as_preview(request_json: *const c_char) -> *mut c_char;
    fn as_job_save(request_json: *const c_char) -> *mut c_char;
    fn as_job_enqueue(request_json: *const c_char) -> *mut c_char;
    fn as_job_delete(request_json: *const c_char) -> *mut c_char;
    fn as_store_purge(request_json: *const c_char) -> *mut c_char;
    fn as_job_claim(request_json: *const c_char) -> *mut c_char;
    fn as_job_transitions(request_json: *const c_char) -> *mut c_char;
    fn as_log_open(request_json: *const c_char) -> *mut c_char;
    fn as_log_event(request_json: *const c_char) -> *mut c_char;
    fn as_log_flush(request_json: *const c_char) -> *mut c_char;
    fn as_log_configure(request_json: *const c_char) -> *mut c_char;
    fn as_log_close(request_json: *const c_char) -> *mut c_char;
    fn as_hw_info(request_json: *const c_char) -> *mut c_char;
    fn as_hw_redetect() -> *mut c_char;
    fn as_hw_benchmark(request_json: *const c_char) -> *mut c_char;
    fn as_hw_reenable(request_json: *const c_char) -> *mut c_char;
    fn as_hw_usage() -> *mut c_char;
    fn as_set_session_caps(request_json: *const c_char) -> *mut c_char;
}

/// Calls a native function that takes UTF-8 text and returns a v1 JSON envelope.
/// The C ABI owns the allocation; parsing finishes before it is released.
fn call_json(
    function: unsafe extern "C" fn(*const c_char) -> *mut c_char,
    input: &str,
) -> Result<serde_json::Value, String> {
    let input = CString::new(input).map_err(|_| "The input contains a NUL byte.".to_string())?;
    unsafe {
        let result = function(input.as_ptr());
        if result.is_null() {
            return Err("Native call ran out of memory.".into());
        }
        let parsed = serde_json::from_slice(CStr::from_ptr(result).to_bytes());
        as_string_free(result);
        parsed.map_err(|error| error.to_string())
    }
}

/// Builds final anchors and segments from a request (see `as_compute_segments`).
pub fn segments(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_compute_segments, request_json)
}

/// Checks anchors for out-of-media points, zero intervals and inverted order.
pub fn validate_anchors(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_validate_anchors, request_json)
}

/// Parses the legacy `HH:MM:SS:MS>HH:MM:SS:MS,...` grammar.
pub fn force_points(text: &str) -> Result<serde_json::Value, String> {
    call_json(as_parse_force_points, text)
}

/// Visual matching between two videos (blocking; see `as_find_anchors`).
pub fn find_anchors(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_find_anchors, request_json)
}

/// Diagnostic scene-frame extraction used by the parity tests (see `as_scene_frames`).
pub fn scene_frames(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_scene_frames, request_json)
}

/// Uniform sampling stage (see `as_uniform_samples`).
pub fn uniform_samples(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_uniform_samples, request_json)
}

/// Single-frame grab at `-ss` after scale+pad (see `as_grab_frame`).
pub fn grab_frame(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_grab_frame, request_json)
}

/// Remap SRT/ASS timestamps, or pass bitmap subtitles through (see `as_remap_subtitles`).
pub fn remap_subtitles(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_remap_subtitles, request_json)
}

/// Scan a WAV for content bounds above a dB threshold (see `as_audio_bounds`).
pub fn audio_bounds(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_audio_bounds, request_json)
}

/// Select foreign audio tracks from a probe-like stream list (see `as_select_tracks`).
pub fn select_tracks(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_select_tracks, request_json)
}

/// Decode one audio stream to 48 kHz stereo PCM and optionally write WAV (see `as_extract_audio`).
pub fn extract_audio(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_extract_audio, request_json)
}

/// Iterative atempo, concat and start delay (see `as_sync_audio`).
pub fn sync_audio(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_sync_audio, request_json)
}

/// Extract subtitle streams and remap text timings (see `as_extract_subtitles`).
pub fn extract_subtitles(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_extract_subtitles, request_json)
}

/// Mux reference plus synced audio/subtitles and publish atomically (see `as_mux`).
pub fn mux(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_mux, request_json)
}

/// Rename a staging file onto the destination with collision policy (see `as_publish`).
pub fn publish(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_publish, request_json)
}

/// Copy the streams appended after the reference tracks (see `as_extract_synced`).
pub fn extract_synced(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_extract_synced, request_json)
}

/// Run one job to completion (see `as_job_run`).
pub fn job_run(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_run, request_json)
}

/// Scan SxxExx pairs (see `as_batch_scan`).
pub fn batch_scan(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_batch_scan, request_json)
}

/// Scan and run each pair (see `as_batch_run`).
pub fn batch_run(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_batch_run, request_json)
}

/// Open the SQLite queue and recover in-flight rows (see `as_store_open`).
pub fn store_open(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_store_open, request_json)
}

/// Read one job row (see `as_job_status`).
pub fn job_status(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_status, request_json)
}

/// Resume a paused, interrupted or failed job (see `as_job_resume`).
pub fn job_resume(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_resume, request_json)
}

/// List jobs in the SQLite queue (see `as_job_list`).
pub fn job_list(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_list, request_json)
}

/// Cooperative pause or cancel (see `as_job_control`).
pub fn job_control(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_control, request_json)
}

/// Remux a source to MP4 for the desktop player (see `as_preview`).
pub fn preview(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_preview, request_json)
}

/// Update a stored job row (see `as_job_save`).
pub fn job_save(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_save, request_json)
}

/// Insert a queued job without running it (see `as_job_enqueue`).
pub fn job_enqueue(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_enqueue, request_json)
}

/// Remove a job from the SQLite queue (see `as_job_delete`).
pub fn job_delete(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_delete, request_json)
}

/// Delete every job row (see `as_store_purge`).
pub fn store_purge(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_store_purge, request_json)
}

/// Atomically claim a queued job for a worker (see `as_job_claim`).
pub fn job_claim(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_claim, request_json)
}

/// Job status transition table (see `as_job_transitions`).
pub fn job_transitions(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_job_transitions, request_json)
}

/// Open the JSONL diagnostic writer (see `as_log_open`).
pub fn log_open(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_log_open, request_json)
}

/// Append one structured log event (see `as_log_event`).
pub fn log_event(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_log_event, request_json)
}

/// Drain the async log writer (see `as_log_flush`).
pub fn log_flush(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_log_flush, request_json)
}

/// Update log level or retention (see `as_log_configure`).
pub fn log_configure(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_log_configure, request_json)
}

/// Join the writer thread (see `as_log_close`).
pub fn log_close(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_log_close, request_json)
}

/// GPU adapters, capabilities and quarantine (see `as_hw_info`).
pub fn hw_info(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_hw_info, request_json)
}

/// Ignore the capability cache and detect GPUs again (see `as_hw_redetect`).
pub fn hw_redetect() -> Result<serde_json::Value, String> {
    unsafe {
        let result = as_hw_redetect();
        if result.is_null() {
            return Err("Native call ran out of memory.".into());
        }
        let parsed = serde_json::from_slice(std::ffi::CStr::from_ptr(result).to_bytes());
        as_string_free(result);
        parsed.map_err(|error| error.to_string())
    }
}

/// Compare CPU and GPU decode throughput (see `as_hw_benchmark`).
pub fn hw_benchmark(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_hw_benchmark, request_json)
}

/// Remove a codec/adapter pair from quarantine (see `as_hw_reenable`).
pub fn hw_reenable(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_hw_reenable, request_json)
}

/// Live CPU and GPU utilization (see `as_hw_usage`).
pub fn hw_usage() -> Result<serde_json::Value, String> {
    unsafe {
        let result = as_hw_usage();
        if result.is_null() {
            return Err("Native call ran out of memory.".into());
        }
        let parsed = serde_json::from_slice(std::ffi::CStr::from_ptr(result).to_bytes());
        as_string_free(result);
        parsed.map_err(|error| error.to_string())
    }
}

/// WebView2 playable codecs and GPU prefs for this session (see `as_set_session_caps`).
pub fn set_session_caps(request_json: &str) -> Result<serde_json::Value, String> {
    call_json(as_set_session_caps, request_json)
}

/// Failure in the same v1 envelope that the native core returns.
fn failure(code: &str, message: &str) -> serde_json::Value {
    serde_json::json!({
        "schemaVersion": 1,
        "ok": false,
        "error": { "code": code, "message": message }
    })
}

pub fn probe(path: &str) -> Result<serde_json::Value, String> {
    if path.is_empty() {
        return Ok(failure("invalid_path", "Media path is empty"));
    }
    // Pre-validation happens before opening: the input must be a local regular file.
    let path = match std::fs::canonicalize(path) {
        Ok(path) => path,
        Err(error) if error.kind() == std::io::ErrorKind::NotFound => {
            return Ok(failure("file_not_found", "Media file was not found"));
        }
        Err(error) => return Ok(failure("invalid_path", &error.to_string())),
    };
    if !path.is_file() {
        return Ok(failure("not_a_file", "Select a regular media file"));
    }
    let Some(path) = path.to_str() else {
        return Ok(failure("invalid_path", "The media path is not valid UTF-8"));
    };
    let path = CString::new(path).map_err(|error| error.to_string())?;
    // The C ABI owns allocation and disposal. Parsing finishes before disposal.
    unsafe {
        let result = as_probe_media(path.as_ptr());
        if result.is_null() {
            return Err("Native media probe ran out of memory.".into());
        }
        let parsed = serde_json::from_slice(CStr::from_ptr(result).to_bytes());
        as_string_free(result);
        parsed.map_err(|error| error.to_string())
    }
}
