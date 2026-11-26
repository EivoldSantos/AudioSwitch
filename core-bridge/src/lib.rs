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
