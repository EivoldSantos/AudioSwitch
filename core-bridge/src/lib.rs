use std::ffi::{c_char, CStr, CString};

extern "C" {
    fn as_probe_media(path: *const c_char) -> *mut c_char;
    fn as_string_free(value: *mut c_char);
}

pub fn probe(path: &str) -> Result<serde_json::Value, String> {
    let path = std::fs::canonicalize(path).map_err(|error| error.to_string())?;
    if !path.is_file() {
        return Err("Select a regular media file.".into());
    }
    let path = path.to_str().ok_or("The media path is not valid UTF-8.")?;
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
