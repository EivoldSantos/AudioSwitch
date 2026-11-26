#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

#[tauri::command]
async fn probe_media(path: String) -> Result<serde_json::Value, String> {
    tauri::async_runtime::spawn_blocking(move || audioswitch_core::probe(&path))
        .await
        .map_err(|error| error.to_string())?
}

fn main() {
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .invoke_handler(tauri::generate_handler![probe_media])
        .run(tauri::generate_context!())
        .expect("Failed to launch AudioSwitch");
}
