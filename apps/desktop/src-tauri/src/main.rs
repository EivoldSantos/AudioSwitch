#![cfg_attr(not(debug_assertions), windows_subsystem = "windows")]

use std::collections::HashSet;
use std::path::{Path, PathBuf};
use std::sync::{Mutex, MutexGuard};
use std::time::{Duration, UNIX_EPOCH};

use serde_json::{json, Value};
use sha2::{Digest, Sha256};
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

fn logs_dir(app: &AppHandle) -> PathBuf {
    let dir = app.path().app_data_dir().unwrap_or_else(|_| PathBuf::from(".")).join("logs");
    let _ = std::fs::create_dir_all(&dir);
    dir
}

fn open_logs(app: &AppHandle, min_level: &str, retention_days: i64) {
    let _ = audioswitch_core::log_open(
        &json!({
            "root": logs_dir(app),
            "minLevel": min_level,
            "retentionDays": retention_days
        })
        .to_string(),
    );
}

fn log_native(
    level: &str,
    operation: &str,
    stage: &str,
    message: &str,
    extra: Value,
    job_id: Option<&str>,
    batch_id: Option<&str>,
) {
    let mut body = json!({
        "level": level,
        "operation": operation,
        "stage": stage,
        "message": message,
        "extra": extra
    });
    if let Some(id) = job_id {
        body["jobId"] = json!(id);
    }
    if let Some(id) = batch_id {
        body["batchId"] = json!(id);
    }
    let _ = audioswitch_core::log_event(&body.to_string());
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
    let size = std::fs::metadata(value).map(|meta| meta.len()).unwrap_or(0);
    Ok(json!({
        "exists": value.exists(),
        "isFile": value.is_file(),
        "isDir": value.is_dir(),
        "size": size,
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
fn job_list(app: AppHandle, progress_only: Option<bool>) -> Result<Value, String> {
    if progress_only == Some(true) {
        return audioswitch_core::job_list(r#"{"progressOnly":true}"#);
    }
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
        let batch_id = config
            .get("batchId")
            .and_then(Value::as_str)
            .filter(|value| !value.is_empty())
            .map(|value| value.to_string())
            .unwrap_or_else(|| {
                let now = std::time::SystemTime::now()
                    .duration_since(std::time::UNIX_EPOCH)
                    .map(|value| value.as_millis())
                    .unwrap_or(0);
                format!("batch-{now}")
            });
        for pair in scan.get("pairs").and_then(Value::as_array).cloned().unwrap_or_default() {
            let mut one = config.clone();
            one["kind"] = json!("single");
            one["batchId"] = json!(batch_id);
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

fn remove_dir_tree(path: &Path, removed: &mut Vec<String>) {
    if !path.exists() {
        return;
    }
    if std::fs::remove_dir_all(path).is_ok() {
        removed.push(path_str(path));
    }
}

fn sidecar_cache_dir(output: &str) -> Option<PathBuf> {
    if output.is_empty() {
        return None;
    }
    Path::new(output).parent().map(|parent| parent.join(".avsync_cache"))
}

fn job_work_dir(id: &str, config: &Value, output: &str) -> PathBuf {
    if let Some(work) = config.get("workDir").and_then(Value::as_str).filter(|value| !value.is_empty()) {
        return Path::new(work).join(id);
    }
    let parent = Path::new(output).parent().unwrap_or_else(|| Path::new("."));
    parent.join(".audioswitch-work").join(id)
}

fn listed_jobs(app: &AppHandle) -> Vec<Value> {
    match audioswitch_core::job_list(&json!({"path": db_path(app)}).to_string()) {
        Ok(listed) => listed
            .get("jobs")
            .and_then(Value::as_array)
            .cloned()
            .unwrap_or_default(),
        Err(_) => Vec::new(),
    }
}

fn job_output_path(job: &Value) -> String {
    job.get("output")
        .and_then(Value::as_str)
        .filter(|value| !value.is_empty())
        .map(str::to_string)
        .or_else(|| {
            job.pointer("/config/output")
                .and_then(Value::as_str)
                .filter(|value| !value.is_empty())
                .map(str::to_string)
        })
        .unwrap_or_default()
}

fn clear_job_caches(jobs: &[Value], extra: Option<&str>, removed: &mut Vec<String>) {
    let mut dirs = Vec::new();
    for job in jobs {
        if let Some(dir) = sidecar_cache_dir(&job_output_path(job)) {
            dirs.push(dir);
        }
    }
    if let Some(path) = extra.filter(|value| !value.is_empty()) {
        dirs.push(PathBuf::from(path));
    }
    dirs.sort();
    dirs.dedup();
    for dir in dirs {
        remove_dir_tree(&dir, removed);
    }
}

fn clear_preview_dir(app: &AppHandle, removed: &mut Vec<String>) {
    let dir = app.path().app_data_dir().unwrap_or_else(|_| PathBuf::from(".")).join("preview");
    remove_dir_tree(&dir, removed);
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
fn clear_cache(app: AppHandle, cache_path: Option<String>) -> Result<Value, String> {
    let jobs = listed_jobs(&app);
    let mut removed = Vec::new();
    clear_job_caches(&jobs, cache_path.as_deref(), &mut removed);
    clear_preview_dir(&app, &mut removed);
    Ok(json!({"schemaVersion": 1, "ok": true, "removed": removed}))
}

#[tauri::command]
fn clear_all_data(app: AppHandle, cache_path: Option<String>) -> Result<Value, String> {
    let jobs = listed_jobs(&app);
    let mut removed = Vec::new();
    clear_job_caches(&jobs, cache_path.as_deref(), &mut removed);
    for job in &jobs {
        let id = job.get("id").and_then(Value::as_str).unwrap_or("");
        if id.is_empty() {
            continue;
        }
        let config = job.get("config").cloned().unwrap_or_else(|| json!({}));
        let output = job_output_path(job);
        remove_dir_tree(&job_work_dir(id, &config, &output), &mut removed);
        remove_preview_files(&app, id, &mut removed);
    }
    clear_preview_dir(&app, &mut removed);
    let purged = audioswitch_core::store_purge(&json!({"path": db_path(&app)}).to_string())?;
    if purged["ok"] != true {
        return Ok(purged);
    }
    {
        let engine = app.state::<Engine>();
        lock_mutex(&engine.running).clear();
        lock_mutex(&engine.previews).clear();
    }
    let mut payload = purged;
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
    let skip_diagnostic = config.get("skipDiagnostic").and_then(Value::as_bool).unwrap_or(false);
    let diagnostic = config
        .get("diagnosticTracks")
        .and_then(Value::as_array)
        .cloned()
        .unwrap_or_default();
    let mut tracks = audio_tracks_of(config.get("ref").and_then(Value::as_str).unwrap_or(""), "ref");
    tracks.extend(audio_tracks_of(
        config.get("foreign").and_then(Value::as_str).unwrap_or(""),
        "foreign",
    ));
    if !diagnostic.is_empty() {
        tracks.retain(|track| {
            diagnostic.iter().any(|pick| {
                pick.get("role").and_then(Value::as_str) == track.get("role").and_then(Value::as_str)
                    && pick.get("index").and_then(Value::as_i64)
                        == track.get("streamIndex").and_then(Value::as_i64)
            })
        });
    } else if skip_diagnostic {
        tracks.clear();
    }
    let output = status.get("output").and_then(Value::as_str).unwrap_or("");
    if !output.is_empty() && Path::new(output).is_file() {
        tracks.extend(audio_tracks_of(output, "output"));
    }
    Ok(json!({"schemaVersion": 1, "ok": true, "tracks": tracks}))
}

const PREVIEW_ALGO: &str = "c60-v1";

struct PreviewReservation {
    app: AppHandle,
    key: String,
}

impl Drop for PreviewReservation {
    fn drop(&mut self) {
        lock_mutex(&self.app.state::<Engine>().previews).remove(&self.key);
    }
}

struct PreviewTarget {
    output: PathBuf,
    progress: PathBuf,
    key: String,
    slug: String,
    dir: PathBuf,
}

fn path_str(path: &Path) -> String {
    path.to_string_lossy().into_owned()
}

fn preview_slug(track_id: Option<&str>, stream: i64) -> String {
    let slug = track_id.map(str::to_string).unwrap_or_else(|| format!("s{stream}"));
    slug.chars()
        .map(|ch| if ch.is_ascii_alphanumeric() { ch } else { '-' })
        .collect()
}

fn fingerprint_hex12(payload: &str) -> String {
    let digest = Sha256::digest(payload.as_bytes());
    let mut out = String::with_capacity(12);
    for byte in digest.iter().take(6) {
        out.push_str(&format!("{byte:02x}"));
    }
    out
}

fn file_fingerprint(path: &str) -> String {
    if path.is_empty() {
        return "0:0".into();
    }
    match std::fs::metadata(path) {
        Ok(meta) => {
            let modified = meta
                .modified()
                .ok()
                .and_then(|time| time.duration_since(UNIX_EPOCH).ok())
                .map(|duration| duration.as_secs())
                .unwrap_or(0);
            format!("{}:{modified}", meta.len())
        }
        Err(_) => "0:0".into(),
    }
}

fn preview_fingerprint(status: &Value, track_id: Option<&str>, stream: i64) -> String {
    let role = track_id.unwrap_or("").split(':').next().unwrap_or("ref");
    let anchors = status
        .pointer("/checkpoint/anchors")
        .and_then(Value::as_array)
        .cloned()
        .unwrap_or_default();
    let map_audio = role == "foreign" && !anchors.is_empty();
    let subtitle = status.pointer("/config/subtitle").and_then(Value::as_str).unwrap_or("");
    let speech_start = status.pointer("/checkpoint/audio/refStart").and_then(Value::as_f64).unwrap_or(0.0);
    let speech_end = status.pointer("/checkpoint/audio/refEnd").and_then(Value::as_f64).unwrap_or(0.0);
    let db_threshold = status.pointer("/config/dbThreshold").and_then(Value::as_f64).unwrap_or(-40.0);
    let anchors_norm = if map_audio {
        let pairs: Vec<(i64, i64)> = anchors
            .iter()
            .filter_map(|anchor| {
                Some((
                    (anchor.get("ref").and_then(Value::as_f64)? * 1000.0).round() as i64,
                    (anchor.get("foreign").and_then(Value::as_f64)? * 1000.0).round() as i64,
                ))
            })
            .collect();
        serde_json::to_string(&pairs).unwrap_or_default()
    } else {
        String::new()
    };
    fingerprint_hex12(&format!(
        "{PREVIEW_ALGO}\0{stream}\0{}\0{}\0{speech_start:.6}\0{speech_end:.6}\0{db_threshold:.2}\0{map_audio}\0{anchors_norm}",
        track_id.unwrap_or(""),
        file_fingerprint(subtitle)
    ))
}

fn resolve_preview(
    app: &AppHandle,
    id: &str,
    track_id: Option<&str>,
    stream: i64,
) -> Result<(PreviewTarget, Value), String> {
    let status = job_status(app.clone(), id.to_string())?;
    let fingerprint = preview_fingerprint(&status, track_id, stream);
    let slug = preview_slug(track_id, stream);
    let dir = app.path().app_data_dir().unwrap_or_else(|_| PathBuf::from(".")).join("preview");
    let _ = std::fs::create_dir_all(&dir);
    let output = dir.join(format!("{id}-{slug}-{fingerprint}-c60.mp4"));
    let progress = PathBuf::from(format!("{}.progress", path_str(&output)));
    let key = path_str(&output);
    Ok((
        PreviewTarget {
            output,
            progress,
            key,
            slug,
            dir,
        },
        status,
    ))
}

fn preview_sidecar(path: &Path) -> Value {
    let sidecar = PathBuf::from(format!("{}.json", path_str(path)));
    std::fs::read_to_string(&sidecar)
        .ok()
        .and_then(|text| serde_json::from_str(&text).ok())
        .unwrap_or(json!({}))
}

fn sidecar_is_valid(meta: &Value) -> bool {
    let version = meta.get("schemaVersion").and_then(Value::as_i64).unwrap_or(0);
    let clips = match meta.get("clips").and_then(Value::as_array) {
        Some(value) if !value.is_empty() => value,
        _ => return false,
    };
    let duration = meta.get("duration").and_then(Value::as_f64).unwrap_or(0.0);
    if version < 1 || duration <= 0.0 {
        return false;
    }
    let sum: f64 = clips
        .iter()
        .filter_map(|clip| clip.get("duration").and_then(Value::as_f64))
        .sum();
    if sum <= 0.0 {
        return false;
    }
    // Concatenated H.264 GOPs run a little past each 10s window.
    let slack = clips.len() as f64 * 3.0 + 0.5;
    duration + 0.05 >= sum && duration <= sum + slack
}

fn preview_is_ready(path: &Path) -> bool {
    if !path.is_file() || !path.metadata().map(|meta| meta.len() > 1024).unwrap_or(false) {
        return false;
    }
    sidecar_is_valid(&preview_sidecar(path))
}

fn discard_invalid_preview(path: &Path) {
    if preview_is_ready(path) {
        return;
    }
    let _ = std::fs::remove_file(path);
    let _ = std::fs::remove_file(format!("{}.json", path_str(path)));
    let _ = std::fs::remove_file(format!("{}.progress", path_str(path)));
}

fn prune_stale_previews(dir: &Path, id: &str, slug: &str, keep: &Path) {
    let prefix = format!("{id}-{slug}-");
    let keep_json = PathBuf::from(format!("{}.json", path_str(keep)));
    let keep_progress = PathBuf::from(format!("{}.progress", path_str(keep)));
    let Ok(entries) = std::fs::read_dir(dir) else {
        return;
    };
    for entry in entries.flatten() {
        let path = entry.path();
        let name = path.file_name().map(|value| value.to_string_lossy().into_owned()).unwrap_or_default();
        if !name.starts_with(&prefix) {
            continue;
        }
        if path == keep || path == keep_json || path == keep_progress {
            continue;
        }
        let _ = std::fs::remove_file(&path);
    }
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

fn preview_ready_payload(path: &Path) -> Value {
    json!({"schemaVersion": 1, "ok": true, "ready": true, "output": path_str(path), "percent": 100, "stage": ""})
}

fn preview_busy_payload(percent: f64, stage: &str) -> Value {
    json!({"schemaVersion": 1, "ok": true, "ready": false, "percent": percent, "stage": stage})
}

#[tauri::command]
fn peek_preview(app: AppHandle, id: String, track_id: Option<String>, audio_stream: Option<i64>) -> Result<Value, String> {
    let (target, status) = match resolve_preview(&app, &id, track_id.as_deref(), audio_stream.unwrap_or(-1)) {
        Ok(value) => value,
        Err(_) => return Ok(preview_busy_payload(0.0, "")),
    };
    if status["ok"] != true {
        return Ok(preview_busy_payload(0.0, ""));
    }
    if preview_is_ready(&target.output) {
        let mut payload = preview_ready_payload(&target.output);
        payload["clips"] = preview_sidecar(&target.output).get("clips").cloned().unwrap_or(json!([]));
        return Ok(payload);
    }
    if let Some((percent, stage)) = read_progress_file(&target.progress) {
        return Ok(preview_busy_payload(percent, &stage));
    }
    Ok(preview_busy_payload(0.0, ""))
}

#[tauri::command]
fn preview_progress(app: AppHandle, id: String, track_id: Option<String>, audio_stream: Option<i64>) -> Result<Value, String> {
    let (target, status) = match resolve_preview(&app, &id, track_id.as_deref(), audio_stream.unwrap_or(-1)) {
        Ok(value) => value,
        Err(_) => return Ok(json!({"schemaVersion": 1, "ok": true, "percent": 0, "stage": ""})),
    };
    if status["ok"] != true {
        return Ok(json!({"schemaVersion": 1, "ok": true, "percent": 0, "stage": ""}));
    }
    if let Some((percent, stage)) = read_progress_file(&target.progress) {
        return Ok(json!({"schemaVersion": 1, "ok": true, "percent": percent, "stage": stage}));
    }
    Ok(json!({"schemaVersion": 1, "ok": true, "percent": 0, "stage": ""}))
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
    let (target, status) = resolve_preview(&app, &id, track_id.as_deref(), stream)?;
    if status["ok"] != true {
        return Ok(status);
    }
    let source = status
        .pointer("/config/ref")
        .and_then(Value::as_str)
        .unwrap_or("")
        .to_string();
    if source.is_empty() {
        return Ok(envelope_err("invalid_request", "Job has no reference video"));
    }
    {
        let engine = app.state::<Engine>();
        let mut busy = lock_mutex(&engine.previews);
        if busy.contains(&target.key) {
            log_native(
                "WARNING",
                "preview",
                "busy",
                "Preview generation already in progress",
                json!({"output": target.key}),
                Some(&id),
                None,
            );
            return Ok(envelope_err("preview_busy", "Preview generation already in progress"));
        }
        if preview_is_ready(&target.output) {
            log_native(
                "INFO",
                "preview",
                "cache",
                "Preview already ready",
                json!({"output": target.key}),
                Some(&id),
                None,
            );
            let mut payload = json!({"schemaVersion": 1, "ok": true, "ready": true, "output": target.key, "cached": true});
            payload["clips"] = preview_sidecar(&target.output).get("clips").cloned().unwrap_or(json!([]));
            return Ok(payload);
        }
        busy.insert(target.key.clone());
    }
    let _reservation = PreviewReservation {
        app: app.clone(),
        key: target.key.clone(),
    };
    discard_invalid_preview(&target.output);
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
    let _ = std::fs::write(&target.progress, r#"{"percent":1,"stage":"extract"}"#);
    let mut request = json!({
        "path": source,
        "output": target.key,
        "audio": audio,
        "audioStream": stream,
        "subtitle": subtitle,
        "speechStart": speech_start,
        "speechEnd": speech_end,
        "dbThreshold": db_threshold,
        "jobId": id
    });
    log_native(
        "INFO",
        "preview",
        "start",
        "Preview generation requested",
        json!({
            "input": source,
            "output": target.key,
            "audio": audio,
            "audioStream": stream,
            "trackId": track_id
        }),
        Some(&id),
        None,
    );
    if role == "foreign" && !anchors.is_empty() {
        request["mapAudio"] = json!(true);
        request["anchors"] = json!(anchors);
    }
    let result = tauri::async_runtime::spawn_blocking(move || audioswitch_core::preview(&request.to_string()))
        .await
        .map_err(|error| error.to_string());
    match result {
        Ok(Ok(value)) => {
            if value["ok"] == true && preview_is_ready(&target.output) {
                prune_stale_previews(&target.dir, &id, &target.slug, &target.output);
                log_native(
                    "INFO",
                    "preview",
                    "done",
                    "Preview generated",
                    json!({"output": target.key}),
                    Some(&id),
                    None,
                );
                return Ok(value);
            }
            let sidecar_path = format!("{}.json", path_str(&target.output));
            let sidecar = preview_sidecar(&target.output);
            let _ = std::fs::remove_file(&target.progress);
            let _ = std::fs::remove_file(&target.output);
            let _ = std::fs::remove_file(&sidecar_path);
            let payload = if value["ok"] == true {
                envelope_err(
                    "preview_failed",
                    if sidecar_is_valid(&sidecar) {
                        "Preview file is incomplete"
                    } else if sidecar.get("clips").is_some() {
                        "Preview metadata does not match the generated clips"
                    } else {
                        "Preview sidecar is missing"
                    },
                )
            } else {
                value
            };
            log_native(
                "ERROR",
                "preview",
                "failed",
                payload
                    .pointer("/error/message")
                    .and_then(Value::as_str)
                    .unwrap_or("Preview failed")
                    .to_string()
                    .as_str(),
                json!({"error": payload.get("error").cloned().unwrap_or(Value::Null)}),
                Some(&id),
                None,
            );
            Ok(payload)
        }
        Ok(Err(error)) | Err(error) => {
            let _ = std::fs::remove_file(&target.progress);
            let _ = std::fs::remove_file(&target.output);
            let _ = std::fs::remove_file(format!("{}.json", path_str(&target.output)));
            log_native(
                "CRITICAL",
                "preview",
                "exception",
                &error,
                json!({"output": target.key}),
                Some(&id),
                None,
            );
            Err(error)
        }
    }
}

#[tauri::command]
fn log_event(
    level: String,
    operation: String,
    stage: String,
    message: String,
    extra: Option<Value>,
    job_id: Option<String>,
    batch_id: Option<String>,
) -> Result<Value, String> {
    log_native(
        &level,
        &operation,
        &stage,
        &message,
        extra.unwrap_or_else(|| json!({})),
        job_id.as_deref(),
        batch_id.as_deref(),
    );
    Ok(json!({"schemaVersion": 1, "ok": true}))
}

#[tauri::command]
fn log_configure(min_level: String, retention_days: i64) -> Result<Value, String> {
    Ok(native_ok(audioswitch_core::log_configure(
        &json!({"minLevel": min_level, "retentionDays": retention_days}).to_string(),
    )))
}

#[tauri::command]
fn open_logs_dir(app: AppHandle) -> Result<Value, String> {
    let dir = logs_dir(&app);
    std::fs::create_dir_all(&dir).map_err(|error| error.to_string())?;
    let path = dir.to_string_lossy().into_owned();
    log_native(
        "INFO",
        "ui",
        "open-logs",
        "Opened logs folder",
        json!({"path": path}),
        None,
        None,
    );
    #[cfg(windows)]
    {
        std::process::Command::new("explorer")
            .arg(&dir)
            .spawn()
            .map_err(|error| error.to_string())?;
    }
    #[cfg(not(windows))]
    {
        std::process::Command::new("xdg-open")
            .arg(&dir)
            .spawn()
            .map_err(|error| error.to_string())?;
    }
    Ok(json!({"schemaVersion": 1, "ok": true, "path": path}))
}

#[tauri::command]
fn hw_info(options: Option<Value>) -> Result<Value, String> {
    let payload = options.unwrap_or_else(|| json!({}));
    audioswitch_core::hw_info(&payload.to_string())
}

#[tauri::command]
fn hw_redetect() -> Result<Value, String> {
    audioswitch_core::hw_redetect()
}

#[tauri::command]
fn hw_benchmark() -> Result<Value, String> {
    audioswitch_core::hw_benchmark("{}")
}

#[tauri::command]
fn hw_reenable(combination: Value) -> Result<Value, String> {
    audioswitch_core::hw_reenable(&combination.to_string())
}

#[tauri::command]
fn hw_usage() -> Result<Value, String> {
    audioswitch_core::hw_usage()
}

#[tauri::command]
fn set_session_caps(payload: Value) -> Result<Value, String> {
    audioswitch_core::set_session_caps(&payload.to_string())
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
            open_logs(&handle, "INFO", 30);
            log_native(
                "INFO",
                "app",
                "startup",
                "Desktop started",
                json!({"webview": "WebView2"}),
                None,
                None,
            );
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
            generate_preview,
            log_event,
            log_configure,
            open_logs_dir,
            clear_cache,
            clear_all_data,
            hw_info,
            hw_redetect,
            hw_benchmark,
            hw_reenable,
            hw_usage,
            set_session_caps
        ])
        .run(tauri::generate_context!())
        .expect("Failed to launch AudioSwitch");
}
