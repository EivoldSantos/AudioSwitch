#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

const VIDEO_EXT: &[&str] = &["mkv", "mp4", "avi", "mov", "ts", "webm"];

#[tauri::command]
async fn probe_media(path: String) -> Result<serde_json::Value, String> {
    tauri::async_runtime::spawn_blocking(move || audioswitch_core::probe(&path))
        .await
        .map_err(|error| error.to_string())?
}

#[tauri::command]
fn list_media_files(path: String) -> Result<Vec<String>, String> {
    let mut names = Vec::new();
    for entry in std::fs::read_dir(&path).map_err(|error| error.to_string())? {
        let entry = entry.map_err(|error| error.to_string())?;
        let file_type = entry.file_type().map_err(|error| error.to_string())?;
        if !file_type.is_file() {
            continue;
        }
        let name = entry.file_name().to_string_lossy().into_owned();
        if let Some(ext) = std::path::Path::new(&name).extension() {
            if VIDEO_EXT.iter().any(|item| ext.eq_ignore_ascii_case(item)) {
                names.push(name);
            }
        }
    }
    names.sort();
    Ok(names)
}

#[tauri::command]
fn path_stat(path: String) -> Result<serde_json::Value, String> {
    let value = std::path::Path::new(&path);
    Ok(serde_json::json!({
        "exists": value.exists(),
        "isFile": value.is_file(),
        "isDir": value.is_dir(),
    }))
}

#[tauri::command]
fn read_text_file(path: String) -> Result<String, String> {
    std::fs::read_to_string(&path).map_err(|error| error.to_string())
}

#[tauri::command]
fn write_text_file(path: String, contents: String) -> Result<(), String> {
    std::fs::write(&path, contents).map_err(|error| error.to_string())
}

fn main() {
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .invoke_handler(tauri::generate_handler![
            probe_media,
            list_media_files,
            path_stat,
            read_text_file,
            write_text_file
        ])
        .run(tauri::generate_context!())
        .expect("Failed to launch AudioSwitch");
}
