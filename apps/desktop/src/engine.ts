import { convertFileSrc, invoke } from "@tauri-apps/api/core";
import { listen, type UnlistenFn } from "@tauri-apps/api/event";
import { open, save } from "@tauri-apps/plugin-dialog";
import type { Envelope, ProbeResult } from "./types";

export function isTauri(): boolean {
  return typeof window !== "undefined" && "__TAURI_INTERNALS__" in window;
}

function unavailable(action: string): Envelope {
  return {
    schemaVersion: 1,
    ok: false,
    error: {
      code: "not_tauri",
      message: `${action}: desktop engine is only available inside the app`,
    },
  };
}

export async function probeMedia(path: string): Promise<ProbeResult> {
  if (!isTauri()) {
    return { schemaVersion: 1, ok: false, error: { code: "not_tauri", message: "Media probe runs inside the desktop app." } };
  }
  return invoke<ProbeResult>("probe_media", { path });
}

export async function listMediaFiles(path: string): Promise<string[]> {
  if (!isTauri()) return [];
  return invoke<string[]>("list_media_files", { path });
}

export async function pathStat(path: string): Promise<{ exists: boolean; isFile: boolean; isDir: boolean; size: number }> {
  if (!isTauri() || !path) return { exists: false, isFile: false, isDir: false, size: 0 };
  const result = await invoke<{ exists: boolean; isFile: boolean; isDir: boolean; size?: number }>("path_stat", { path });
  return { ...result, size: typeof result.size === "number" ? result.size : 0 };
}

export async function readTextFile(path: string): Promise<string> {
  if (!isTauri()) throw new Error("not_tauri");
  return invoke<string>("read_text_file", { path });
}

export async function writeTextFile(path: string, contents: string): Promise<void> {
  if (!isTauri()) throw new Error("not_tauri");
  await invoke("write_text_file", { path, contents });
}

export async function pickFile(filters?: { name: string; extensions: string[] }[]): Promise<string | null> {
  if (!isTauri()) return pickBrowser();
  const value = await open({ multiple: false, directory: false, filters });
  return typeof value === "string" ? value : null;
}

export async function pickFolder(): Promise<string | null> {
  if (!isTauri()) return null;
  const value = await open({ multiple: false, directory: true });
  return typeof value === "string" ? value : null;
}

export async function pickSave(defaultPath?: string, filters?: { name: string; extensions: string[] }[]): Promise<string | null> {
  if (!isTauri()) return null;
  const value = await save({
    defaultPath,
    filters: filters ?? [{ name: "JSON", extensions: ["json"] }],
  });
  return typeof value === "string" ? value : null;
}

function pickBrowser(): Promise<string | null> {
  return new Promise((resolve) => {
    const input = document.createElement("input");
    input.type = "file";
    input.addEventListener("change", () => {
      const file = input.files?.[0];
      resolve(file ? file.name : null);
    });
    input.click();
  });
}

export function previewUrl(path: string): string {
  if (!isTauri() || !path) return "";
  return convertFileSrc(path);
}

export async function listJobs(): Promise<Envelope> {
  if (!isTauri()) return unavailable("job_list");
  return invoke<Envelope>("job_list");
}

export async function listJobProgress(): Promise<Envelope> {
  if (!isTauri()) return unavailable("job_list");
  return invoke<Envelope>("job_list", { progressOnly: true });
}

export async function jobStatus(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("job_status");
  return invoke<Envelope>("job_status", { id });
}

export async function setConcurrency(value: number): Promise<void> {
  if (!isTauri()) return;
  await invoke("set_concurrency", { value });
}

export async function onJobEvent(handler: (payload: unknown) => void): Promise<UnlistenFn | null> {
  if (!isTauri()) return null;
  return listen("job-event", (event) => handler(event.payload));
}

export async function startJob(config: unknown): Promise<Envelope> {
  if (!isTauri()) return unavailable("start_job");
  return invoke<Envelope>("start_job", { config });
}

export async function pauseJob(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("pause_job");
  return invoke<Envelope>("pause_job", { id });
}

export async function resumeJob(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("resume_job");
  return invoke<Envelope>("resume_job", { id });
}

export async function cancelJob(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("cancel_job");
  return invoke<Envelope>("cancel_job", { id });
}

export async function deleteJob(id: string, deleteOutput = false): Promise<Envelope> {
  if (!isTauri()) return unavailable("delete_job");
  return invoke<Envelope>("delete_job", { id, deleteOutput });
}

export async function clearCache(cachePath?: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("clear_cache");
  return invoke<Envelope>("clear_cache", { cachePath: cachePath || null });
}

export async function clearAllData(cachePath?: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("clear_all_data");
  return invoke<Envelope>("clear_all_data", { cachePath: cachePath || null });
}

export async function retryJob(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("retry_job");
  return invoke<Envelope>("retry_job", { id });
}

export async function approveReview(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("approve_review");
  return invoke<Envelope>("approve_review", { id });
}

export async function recalculateReview(id: string, anchors: unknown): Promise<Envelope> {
  if (!isTauri()) return unavailable("recalculate_review");
  return invoke<Envelope>("recalculate_review", { id, anchors });
}

export async function listPreviewTracks(id: string): Promise<Envelope> {
  if (!isTauri()) return unavailable("list_preview_tracks");
  return invoke<Envelope>("list_preview_tracks", { id });
}

export async function peekPreview(
  id: string,
  audio?: { streamIndex?: number; trackId?: string },
): Promise<Envelope & { ready?: boolean; output?: string; percent?: number; stage?: string }> {
  if (!isTauri()) return unavailable("peek_preview");
  return invoke("peek_preview", {
    id,
    trackId: audio?.trackId ?? null,
    audioStream: audio?.streamIndex ?? null,
  });
}

export async function previewProgress(
  id: string,
  audio?: { streamIndex?: number; trackId?: string },
): Promise<Envelope & { percent?: number; stage?: string }> {
  if (!isTauri()) return unavailable("preview_progress");
  return invoke("preview_progress", {
    id,
    trackId: audio?.trackId ?? null,
    audioStream: audio?.streamIndex ?? null,
  });
}

export async function generatePreview(
  id: string,
  audio?: { path?: string; streamIndex?: number; trackId?: string },
): Promise<Envelope> {
  if (!isTauri()) return unavailable("generate_preview");
  return invoke<Envelope>("generate_preview", {
    id,
    audioPath: audio?.path ?? null,
    audioStream: audio?.streamIndex ?? null,
    trackId: audio?.trackId ?? null,
  });
}

export async function configureLogs(minLevel: string, retentionDays: number): Promise<Envelope> {
  if (!isTauri()) return unavailable("log_configure");
  return invoke<Envelope>("log_configure", { minLevel, retentionDays });
}

export async function openLogsDir(): Promise<Envelope> {
  if (!isTauri()) return unavailable("open_logs_dir");
  return invoke<Envelope>("open_logs_dir");
}

export async function hwInfo(options?: unknown): Promise<Envelope> {
  if (!isTauri()) return unavailable("hw_info");
  return invoke<Envelope>("hw_info", { options: options ?? {} });
}

export async function hwRedetect(): Promise<Envelope> {
  if (!isTauri()) return unavailable("hw_redetect");
  return invoke<Envelope>("hw_redetect");
}

export async function hwBenchmark(): Promise<Envelope> {
  if (!isTauri()) return unavailable("hw_benchmark");
  return invoke<Envelope>("hw_benchmark");
}

export async function hwReenable(combination: unknown): Promise<Envelope> {
  if (!isTauri()) return unavailable("hw_reenable");
  return invoke<Envelope>("hw_reenable", { combination });
}

export async function hwUsage(): Promise<Envelope> {
  if (!isTauri()) return unavailable("hw_usage");
  return invoke<Envelope>("hw_usage");
}

export async function setSessionCaps(payload: unknown): Promise<Envelope> {
  if (!isTauri()) return unavailable("set_session_caps");
  return invoke<Envelope>("set_session_caps", { payload });
}

export function playableCodecs(): string[] {
  if (typeof document === "undefined") return ["avc1"];
  const video = document.createElement("video");
  const types = [
    'video/mp4; codecs="avc1.42E01E"',
    'video/mp4; codecs="avc1.640028"',
    'video/mp4; codecs="hvc1.1.6.L93.B0"',
    'video/mp4; codecs="hev1.1.6.L93.B0"',
    'video/mp4; codecs="av01.0.01M.08"',
    'video/webm; codecs="vp09.00.10.08"',
  ];
  const names: Record<string, string> = {
    avc1: "avc1",
    hvc1: "hvc1",
    hev1: "hev1",
    av01: "av01",
    vp09: "vp9",
  };
  const found = new Set<string>(["avc1"]);
  for (const type of types) {
    if (video.canPlayType(type)) {
      for (const [key, value] of Object.entries(names)) {
        if (type.includes(key)) found.add(value);
      }
    }
  }
  return [...found];
}
