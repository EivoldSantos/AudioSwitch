#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::sync::{Mutex, MutexGuard};
use std::time::Duration;

use serde_json::{json, Value};
use tauri::{AppHandle, Emitter, Manager, State};

const VIDEO_EXT: &[&str] = &["mkv", "mp4", "avi", "mov", "ts", "webm"];

struct Engine {
    running: Mutex<HashSet<String>>,
    concurrency: Mutex<usize>,
    previews: Mutex<HashSet<String>>,
    wake: Mutex<bool>,
    waiter: Mutex<Option<std::thread::Thread>>,
}

fn lock_mutex<T>(mutex: &Mutex<T>) -> MutexGuard<'_, T> {
    mutex.lock().unwrap_or_else(|poisoned| poisoned.into_inner())
}

fn wake_queue(app: &AppHandle) {
    let waiter = {
        let engine = app.state::<Engine>();
        *lock_mutex(&engine.wake) = true;
        let guard = lock_mutex(&engine.waiter);
        guard.clone()
    };
    if let Some(thread) = waiter {
        thread.unpark();
    }
}

fn db_path(app: &AppHandle) -> PathBuf {
    let dir = app.path().app_data_dir().unwrap_or_else(|_| PathBuf::from("."));
    let _ = std::fs::create_dir_all(&dir);
    dir.join("audioswitch.db")
}

fn with_db(app: &AppHandle, mut request: Value) -> Value {
    request["path"] = json!(db_path(app));
    request
}

fn emit_job(app: &AppHandle, payload: &Value) {
    let _ = app.emit("job-event", payload);
}

fn envelope_err(code: &str, message: &str) -> Value {
    json!({"schemaVersion": 1, "ok": false, "error": {"code": code, "message": message}})
}

fn join_media(dir: &str, name: &str) -> String {
    Path::new(dir).join(name).to_string_lossy().into_owned()
}

fn native_ok(result: Result<Value, String>) -> Value {
    match result {
        Ok(value) => value,
        Err(error) => envelope_err("internal_error", &error),
    }
}

fn pump_queue(app: &AppHandle) {
    let listed = native_ok(audioswitch_core::job_list(&json!({"path": db_path(app)}).to_string()));
    let jobs = listed.get("jobs").and_then(Value::as_array).cloned().unwrap_or_default();
    let engine = app.state::<Engine>();
    let cap = (*lock_mutex(&engine.concurrency)).max(1);
    let mut launch: Vec<(String, Value)> = Vec::new();
    {
        let mut running = lock_mutex(&engine.running);
        for job in jobs {
            let status = job.get("status").and_then(Value::as_str).unwrap_or("");
            let id = job.get("id").and_then(Value::as_str).unwrap_or("").to_string();
            if status != "queued" || id.is_empty() || running.contains(&id) {
                continue;
            }
            if running.len() + launch.len() >= cap {
                break;
            }
            let claimed = native_ok(audioswitch_core::job_claim(&with_db(app, json!({"id": id.clone()})).to_string()));
            if claimed["ok"] != true {
                continue;
            }
            let mut config = job.get("config").cloned().unwrap_or_else(|| json!({}));
            config["dbPath"] = json!(db_path(app));
            config["jobId"] = json!(id.clone());
            running.insert(id.clone());
            launch.push((id, config));
        }
    }
    for (id, config) in launch {
        let app_clone = app.clone();
        std::thread::spawn(move || {
            let result = native_ok(audioswitch_core::job_run(&config.to_string()));
            lock_mutex(&app_clone.state::<Engine>().running).remove(&id);
            emit_job(&app_clone, &result);
            wake_queue(&app_clone);
        });
    }
}

fn spawn_worker(app: AppHandle) {
    std::thread::spawn(move || {
        {
            let engine = app.state::<Engine>();
            *lock_mutex(&engine.waiter) = Some(std::thread::current());
        }
        loop {
            pump_queue(&app);
            let skip_wait = {
                let engine = app.state::<Engine>();
                let mut wake = lock_mutex(&engine.wake);
                let skip = *wake;
                *wake = false;
                skip
            };
            if !skip_wait {
                std::thread::park_timeout(Duration::from_secs(2));
                let engine = app.state::<Engine>();
                *lock_mutex(&engine.wake) = false;
            }
        }
    });
}

#[tauri::command]
async fn probe_media(path: String) -> Result<Value, String> {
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
fn path_stat(path: String) -> Result<Value, String> {
    let value = std::path::Path::new(&path);
    Ok(json!({
        "exists": value.exists(),
        "isFile": value.is_file(),
        "isDir": value.is_dir(),
    }))
}

#[tauri::command]
fn allowed_text_path(path: &Path) -> bool {
    let ext = path
        .extension()
        .and_then(|value| value.to_str())
        .unwrap_or("")
        .to_ascii_lowercase();
    matches!(ext.as_str(), "json" | "txt" | "srt" | "ass" | "ssa" | "csv" | "md")
        && path.is_absolute()
        && !path.to_string_lossy().contains("..")
}

#[tauri::command]
fn read_text_file(path: String) -> Result<String, String> {
    let file = Path::new(&path);
    if !allowed_text_path(file) {
        return Err("Path is not allowed".into());
    }
    std::fs::read_to_string(file).map_err(|error| error.to_string())
}

#[tauri::command]
fn write_text_file(path: String, contents: String) -> Result<(), String> {
    let file = Path::new(&path);
    if !allowed_text_path(file) {
        return Err("Path is not allowed".into());
    }
    std::fs::write(file, contents).map_err(|error| error.to_string())
}

#[tauri::command]
fn store_open(app: AppHandle) -> Result<Value, String> {
    audioswitch_core::store_open(&json!({"path": db_path(&app)}).to_string())
}

#[tauri::command]
fn job_list(app: AppHandle) -> Result<Value, String> {
    audioswitch_core::job_list(&json!({"path": db_path(&app)}).to_string())
}

#[tauri::command]
fn job_status(app: AppHandle, id: String) -> Result<Value, String> {
    audioswitch_core::job_status(&with_db(&app, json!({"id": id})).to_string())
}

#[tauri::command]
fn set_concurrency(engine: State<Engine>, value: usize) {
    *lock_mutex(&engine.concurrency) = value.max(1);
}

fn enqueue_one(app: &AppHandle, mut config: Value) -> Value {
    config["dbPath"] = json!(db_path(app));
    if let Some(id) = config.get("jobId").and_then(Value::as_str) {
        if looks_like_episode(id) {
            if config.get("displayId").and_then(Value::as_str).unwrap_or("").is_empty() {
                config["displayId"] = json!(id);
            }
            config.as_object_mut().map(|map| map.remove("jobId"));
        }
    }
    let result = native_ok(audioswitch_core::job_enqueue(&config.to_string()));
    emit_job(app, &result);
    wake_queue(app);
    pump_queue(app);
    result
}

fn looks_like_episode(id: &str) -> bool {
    let bytes = id.as_bytes();
    if bytes.len() < 6 || (bytes[0] != b'S' && bytes[0] != b's') {
        return false;
    }
    let mut i = 1;
    if i >= bytes.len() || !bytes[i].is_ascii_digit() {
        return false;
    }
    while i < bytes.len() && bytes[i].is_ascii_digit() {
        i += 1;
    }
    if i >= bytes.len() || (bytes[i] != b'E' && bytes[i] != b'e') {
        return false;
    }
    i += 1;
    if i >= bytes.len() || !bytes[i].is_ascii_digit() {
        return false;
    }
    while i < bytes.len() && bytes[i].is_ascii_digit() {
        i += 1;
    }
    i == bytes.len()
}

#[tauri::command]
fn start_job(app: AppHandle, config: Value) -> Result<Value, String> {
    let kind = config.get("kind").and_then(Value::as_str).unwrap_or("single").to_string();
    if kind == "batch" {
        let scan = native_ok(audioswitch_core::batch_scan(&config.to_string()));
        if scan["ok"] != true {
            return Ok(scan);
        }
        let mut jobs = Vec::new();
        let ref_dir = config.get("refDir").and_then(Value::as_str).unwrap_or("").to_string();
        let foreign_dir = config.get("foreignDir").and_then(Value::as_str).unwrap_or("").to_string();
        let output_dir = config.get("outputDir").and_then(Value::as_str).unwrap_or("").to_string();
        for pair in scan.get("pairs").and_then(Value::as_array).cloned().unwrap_or_default() {
            let mut one = config.clone();
            one["kind"] = json!("single");
            let id = pair.get("id").and_then(Value::as_str).unwrap_or("").to_string();
            one["displayId"] = json!(id);
            one.as_object_mut().map(|map| map.remove("jobId"));
            one["ref"] = json!(join_media(&ref_dir, pair.get("ref").and_then(Value::as_str).unwrap_or("")));
            one["foreign"] = json!(join_media(&foreign_dir, pair.get("foreign").and_then(Value::as_str).unwrap_or("")));
            one["output"] = json!(join_media(&output_dir, pair.get("output").and_then(Value::as_str).unwrap_or("")));
            jobs.push(enqueue_one(&app, one));
        }
        return Ok(json!({"schemaVersion": 1, "ok": true, "jobs": jobs, "scanned": scan}));
    }
    Ok(enqueue_one(&app, config))
}

#[tauri::command]
async fn resume_job(app: AppHandle, id: String) -> Result<Value, String> {
    let payload = with_db(&app, json!({"id": id.clone(), "defer": true})).to_string();
    let result = tauri::async_runtime::spawn_blocking(move || audioswitch_core::job_resume(&payload))
        .await
        .map_err(|error| error.to_string())??;
    emit_job(&app, &result);
    wake_queue(&app);
    pump_queue(&app);
    Ok(result)
}

#[tauri::command]
fn pause_job(app: AppHandle, id: String) -> Result<Value, String> {
    let result = audioswitch_core::job_control(&with_db(&app, json!({"id": id, "action": "pause"})).to_string())?;
    emit_job(&app, &result);
    Ok(result)
}

#[tauri::command]
fn cancel_job(app: AppHandle, id: String) -> Result<Value, String> {
    let result = audioswitch_core::job_control(&with_db(&app, json!({"id": id, "action": "cancel"})).to_string())?;
    emit_job(&app, &result);
    Ok(result)
}

fn same_path(left: &str, right: &str) -> bool {
    !left.is_empty() && (left == right || left.eq_ignore_ascii_case(right) || Path::new(left) == Path::new(right))
}

fn is_protected_path(path: &str, config: &Value) -> bool {
    ["ref", "foreign", "subtitle", "refDir", "foreignDir"]
        .iter()
        .any(|key| config.get(*key).and_then(Value::as_str).is_some_and(|value| same_path(path, value)))
}

fn remove_generated_file(path: &str, removed: &mut Vec<String>) {
    if path.is_empty() {
        return;
    }
    let file = Path::new(path);
    if file.is_file() && std::fs::remove_file(file).is_ok() {
        removed.push(path.to_string());
    }
    let progress = PathBuf::from(format!("{path}.progress"));
    if progress.is_file() {
        let _ = std::fs::remove_file(&progress);
    }
    for extra in [".as-preview.wav", ".as-preview.m4a"] {
        let sidecar = PathBuf::from(format!("{path}{extra}"));
        if sidecar.is_file() {
            let _ = std::fs::remove_file(&sidecar);
        }
    }
}

fn remove_preview_files(app: &AppHandle, id: &str, removed: &mut Vec<String>) {
    let dir = app.path().app_data_dir().unwrap_or_else(|_| PathBuf::from(".")).join("preview");
    let prefix = format!("{id}-");
    let Ok(entries) = std::fs::read_dir(&dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        let name = path.file_name().map(|value| value.to_string_lossy().into_owned()).unwrap_or_default();
        if name.starts_with(&prefix) && std::fs::remove_file(&path).is_ok() {
            removed.push(path_str(&path));
        }
    }
}

#[tauri::command]
fn delete_job(app: AppHandle, id: String, delete_output: Option<bool>) -> Result<Value, String> {
    let result = audioswitch_core::job_delete(&with_db(&app, json!({"id": id})).to_string())?;
    if result["ok"] != true {
        return Ok(result);
    }
    // O worker remove o id de `running` ao terminar; a exclusão só impede reescrita.
    let mut removed = Vec::new();
    remove_preview_files(&app, &id, &mut removed);
    if delete_output.unwrap_or(false) {
        let config = result.get("config").cloned().unwrap_or_else(|| json!({}));
        let mut candidates = Vec::new();
        if let Some(output) = result.get("output").and_then(Value::as_str) {
            candidates.push(output.to_string());
        }
        for key in ["output", "outputAudio", "outputCsv"] {
            if let Some(path) = config.get(key).and_then(Value::as_str) {
                candidates.push(path.to_string());
            }
        }
        candidates.sort();
        candidates.dedup();
        for path in candidates {
            if is_protected_path(&path, &config) {
                continue;
            }
            let file = Path::new(&path);
            if file.is_dir() {
                continue;
            }
            remove_generated_file(&path, &mut removed);
        }
    }
    let mut payload = result;
    payload["removed"] = json!(removed);
    emit_job(&app, &payload);
    Ok(payload)
}

#[tauri::command]
async fn retry_job(app: AppHandle, id: String) -> Result<Value, String> {
    resume_job(app, id).await
}

#[tauri::command]
async fn approve_review(app: AppHandle, id: String) -> Result<Value, String> {
    resume_job(app, id).await
}

#[tauri::command]
fn recalculate_review(app: AppHandle, id: String, anchors: Value) -> Result<Value, String> {
    let status = job_status(app.clone(), id.clone())?;
    if status["ok"] != true {
        return Ok(status);
    }
    let mut checkpoint = status.get("checkpoint").cloned().unwrap_or_else(|| json!({}));
    let audio = checkpoint.get("audio").cloned().unwrap_or(json!({}));
    let min_segment = status
        .pointer("/config/minSegmentDuration")
        .and_then(Value::as_f64)
        .unwrap_or(5.0);
    let request = json!({
        "schemaVersion": 1,
        "policy": "legacy",
        "minSegmentDuration": min_segment,
        "audio": {
            "refStart": audio.get("refStart").and_then(Value::as_f64).unwrap_or(0.0),
            "refEnd": audio.get("refEnd").and_then(Value::as_f64).unwrap_or(0.0),
            "foreignStart": audio.get("foreignStart").and_then(Value::as_f64).unwrap_or(0.0),
            "foreignEnd": audio.get("foreignEnd").and_then(Value::as_f64).unwrap_or(0.0)
        },
        "anchors": anchors
    });
    let computed = audioswitch_core::segments(&request.to_string())?;
    if computed["ok"] != true {
        return Ok(computed);
    }
    checkpoint["anchors"] = computed.get("anchors").cloned().unwrap_or(anchors);
    checkpoint["segments"] = computed.get("segments").cloned().unwrap_or(json!([]));
    let saved = audioswitch_core::job_save(
        &with_db(
            &app,
            json!({"id": id, "checkpoint": checkpoint, "status": "paused", "stage": "matching"}),
        )
        .to_string(),
    )?;
    emit_job(&app, &saved);
    Ok(saved)
}

fn audio_tracks_of(path: &str, role: &str) -> Vec<Value> {
    if path.is_empty() {
        return Vec::new();
    }
    let probed = native_ok(audioswitch_core::probe(path));
    let mut tracks = Vec::new();
    for stream in probed.get("streams").and_then(Value::as_array).cloned().unwrap_or_default() {
        if stream.get("type").and_then(Value::as_str) != Some("audio") {
            continue;
        }
        let index = stream.get("index").and_then(Value::as_i64).unwrap_or(-1);
        tracks.push(json!({
            "id": format!("{role}:{index}"),
            "role": role,
            "path": path,
            "streamIndex": index,
            "language": stream.get("language").cloned().unwrap_or(Value::Null),
            "codec": stream.get("codec").and_then(Value::as_str).unwrap_or(""),
            "title": stream.get("title").cloned().unwrap_or(Value::Null),
        }));
    }
    tracks
}

#[tauri::command]
fn list_preview_tracks(app: AppHandle, id: String) -> Result<Value, String> {
    let status = job_status(app, id)?;
    if status["ok"] != true {
        return Ok(status);
    }
    let config = status.get("config").cloned().unwrap_or(json!({}));
    let mut tracks = audio_tracks_of(config.get("ref").and_then(Value::as_str).unwrap_or(""), "ref");
    tracks.extend(audio_tracks_of(
        config.get("foreign").and_then(Value::as_str).unwrap_or(""),
        "foreign",
    ));
    let output = status.get("output").and_then(Value::as_str).unwrap_or("");
    if !output.is_empty() && Path::new(output).is_file() {
        tracks.extend(audio_tracks_of(output, "output"));
    }
    Ok(json!({"schemaVersion": 1, "ok": true, "tracks": tracks}))
}

fn preview_is_ready(path: &Path) -> bool {
    if !path.is_file() || !path.metadata().map(|meta| meta.len() > 1024).unwrap_or(false) {
        return false;
    }
    let sidecar = PathBuf::from(format!("{}.json", path_str(path)));
    sidecar.is_file()
}

fn path_str(path: &Path) -> String {
    path.to_string_lossy().into_owned()
}

fn read_progress_file(path: &Path) -> Option<(f64, String)> {
    if !path.is_file() {
        return None;
    }
    let parsed: Value = serde_json::from_str(&std::fs::read_to_string(path).ok()?).ok()?;
    Some((
        parsed.get("percent").and_then(Value::as_f64).unwrap_or(1.0),
        parsed.get("stage").and_then(Value::as_str).unwrap_or("extract").to_string(),
    ))
}

#[allow(dead_code)]
fn find_job_preview(dir: &Path, id: &str) -> Option<PathBuf> {
    let prefix = format!("{id}-");
    let entries = std::fs::read_dir(dir).ok()?;
    for entry in entries.flatten() {
        let path = entry.path();
        let name = path.file_name()?.to_string_lossy();
        if name.starts_with(&prefix) && name.ends_with(".mp4") && !name.ends_with(".progress") && preview_is_ready(&path) {
            return Some(path);
        }
    }
    None
}

fn find_job_progress(dir: &Path, id: &str) -> Option<(f64, String)> {
    let prefix = format!("{id}-");
    let entries = std::fs::read_dir(dir).ok()?;
    for entry in entries.flatten() {
        let path = entry.path();
        let name = path.file_name()?.to_string_lossy();
        if name.starts_with(&prefix) && name.ends_with(".progress") {
            if let Some(parsed) = read_progress_file(&path) {
                return Some(parsed);
            }
        }
    }
    None
}

fn preview_ready_payload(path: &Path) -> Value {
    json!({"schemaVersion": 1, "ok": true, "ready": true, "output": path_str(path), "percent": 100, "stage": ""})
}

fn preview_busy_payload(percent: f64, stage: &str) -> Value {
    json!({"schemaVersion": 1, "ok": true, "ready": false, "percent": percent, "stage": stage})
}

fn preview_output_path(app: &AppHandle, id: &str, track_id: Option<&str>, stream: i64) -> PathBuf {
    let dir = app.path().app_data_dir().unwrap_or_else(|_| PathBuf::from(".")).join("preview");
    let _ = std::fs::create_dir_all(&dir);
    let slug = track_id.map(str::to_string).unwrap_or_else(|| format!("s{stream}"));
    let safe: String = slug
        .chars()
        .map(|ch| if ch.is_ascii_alphanumeric() { ch } else { '-' })
        .collect();
    dir.join(format!("{id}-{safe}-c60.mp4"))
}

#[tauri::command]
fn peek_preview(app: AppHandle, id: String, track_id: Option<String>, audio_stream: Option<i64>) -> Result<Value, String> {
    let output = preview_output_path(&app, &id, track_id.as_deref(), audio_stream.unwrap_or(-1));
    let progress = PathBuf::from(format!("{}.progress", path_str(&output)));
    let dir = output.parent().map(Path::to_path_buf).unwrap_or_else(|| output.clone());
    if preview_is_ready(&output) {
        let mut payload = preview_ready_payload(&output);
        payload["clips"] = preview_sidecar(&output).get("clips").cloned().unwrap_or(json!([]));
        return Ok(payload);
    }
    if let Some((percent, stage)) = read_progress_file(&progress).or_else(|| find_job_progress(&dir, &id)) {
        return Ok(preview_busy_payload(percent, &stage));
    }
    Ok(preview_busy_payload(0.0, ""))
}

#[tauri::command]
fn preview_progress(app: AppHandle, id: String, track_id: Option<String>, audio_stream: Option<i64>) -> Result<Value, String> {
    let output = preview_output_path(&app, &id, track_id.as_deref(), audio_stream.unwrap_or(-1));
    let path = PathBuf::from(format!("{}.progress", output.to_string_lossy()));
    if !path.is_file() {
        return Ok(json!({"schemaVersion": 1, "ok": true, "percent": 0, "stage": ""}));
    }
    let text = std::fs::read_to_string(&path).unwrap_or_default();
    let parsed: Value = serde_json::from_str(&text).unwrap_or(json!({}));
    Ok(json!({
        "schemaVersion": 1,
        "ok": true,
        "percent": parsed.get("percent").and_then(Value::as_f64).unwrap_or(0.0),
        "stage": parsed.get("stage").and_then(Value::as_str).unwrap_or("")
    }))
}

#[tauri::command]
fn preview_sidecar(path: &Path) -> Value {
    let sidecar = PathBuf::from(format!("{}.json", path_str(path)));
    std::fs::read_to_string(&sidecar)
        .ok()
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or(json!({}))
}

#[tauri::command]
async fn generate_preview(
    app: AppHandle,
    id: String,
    audio_path: Option<String>,
    audio_stream: Option<i64>,
    track_id: Option<String>,
) -> Result<Value, String> {
    let stream = audio_stream.unwrap_or(-1);
    let output = preview_output_path(&app, &id, track_id.as_deref(), stream);
    let key = path_str(&output);
    {
        let engine = app.state::<Engine>();
        let mut busy = lock_mutex(&engine.previews);
        if busy.contains(&key) {
            return Ok(json!({"schemaVersion": 1, "ok": true, "ready": false, "percent": 1, "stage": "extract"}));
        }
        if preview_is_ready(&output) {
            let mut payload = json!({"schemaVersion": 1, "ok": true, "output": key, "cached": true});
            payload["clips"] = preview_sidecar(&output).get("clips").cloned().unwrap_or(json!([]));
            return Ok(payload);
        }
        busy.insert(key.clone());
    }
    let status = job_status(app.clone(), id.clone())?;
    if status["ok"] != true {
        lock_mutex(&app.state::<Engine>().previews).remove(&key);
        return Ok(status);
    }
    let source = status
        .pointer("/config/ref")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    if source.is_empty() {
        lock_mutex(&app.state::<Engine>().previews).remove(&key);
        return Ok(envelope_err("invalid_request", "Job has no reference video"));
    }
    let audio = audio_path.filter(|value| !value.is_empty()).unwrap_or_else(|| source.clone());
    let role = track_id.as_deref().unwrap_or("").split(':').next().unwrap_or("ref");
    let anchors = status
        .pointer("/checkpoint/anchors")
        .and_then(Value::as_array)
        .cloned()
        .unwrap_or_default();
    let subtitle = status.pointer("/config/subtitle").and_then(Value::as_str).unwrap_or("").to_string();
    let speech_start = status.pointer("/checkpoint/audio/refStart").and_then(Value::as_f64).unwrap_or(0.0);
    let speech_end = status.pointer("/checkpoint/audio/refEnd").and_then(Value::as_f64).unwrap_or(0.0);
    let db_threshold = status.pointer("/config/dbThreshold").and_then(Value::as_f64).unwrap_or(-40.0);
    let progress = PathBuf::from(format!("{}.progress", path_str(&output)));
    let _ = std::fs::write(&progress, r#"{"percent":1,"stage":"extract"}"#);
    let mut request = json!({
        "path": source,
        "output": path_str(&output),
        "audio": audio,
        "audioStream": stream,
        "subtitle": subtitle,
        "speechStart": speech_start,
        "speechEnd": speech_end,
        "dbThreshold": db_threshold
    });
    if role == "foreign" && !anchors.is_empty() {
        request["mapAudio"] = json!(true);
        request["anchors"] = json!(anchors);
    }
    let result = tauri::async_runtime::spawn_blocking(move || audioswitch_core::preview(&request.to_string()))
        .await
        .map_err(|error| error.to_string());
    lock_mutex(&app.state::<Engine>().previews).remove(&key);
    match result {
        Ok(Ok(value)) => {
            if value["ok"] == true && preview_is_ready(&output) {
                return Ok(value);
            }
            let _ = std::fs::remove_file(&progress);
            let _ = std::fs::remove_file(&output);
            Ok(if value["ok"] == true {
                envelope_err("preview_failed", "Preview sidecar is missing")
            } else {
                value
            })
        }
        Ok(Err(error)) | Err(error) => {
            let _ = std::fs::remove_file(&progress);
            let _ = std::fs::remove_file(&output);
            Err(error)
        }
    }
}

fn main() {
    tauri::Builder::default()
        .plugin(tauri_plugin_dialog::init())
        .manage(Engine {
            running: Mutex::new(HashSet::new()),
            concurrency: Mutex::new(1),
            previews: Mutex::new(HashSet::new()),
            wake: Mutex::new(false),
            waiter: Mutex::new(None),
        })
        .setup(|app| {
            let handle = app.handle().clone();
            let path = db_path(&handle);
            let _ = audioswitch_core::store_open(&json!({"path": path}).to_string());
            spawn_worker(handle);
            Ok(())
        })
        .invoke_handler(tauri::generate_handler![
            probe_media,
            list_media_files,
            path_stat,
            read_text_file,
            write_text_file,
            store_open,
            job_list,
            job_status,
            set_concurrency,
            start_job,
            resume_job,
            pause_job,
            cancel_job,
            delete_job,
            retry_job,
            approve_review,
            recalculate_review,
            list_preview_tracks,
            peek_preview,
            preview_progress,
            generate_preview
        ])
        .run(tauri::generate_context!())
        .expect("Failed to launch AudioSwitch");
}
