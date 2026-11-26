use std::ffi::{c_char, CStr, CString};

extern "C" {
    fn as_probe_media(path: *const c_char) -> *mut c_char;
    fn as_string_free(value: *mut c_char);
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
