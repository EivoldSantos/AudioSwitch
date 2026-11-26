import { invoke } from "@tauri-apps/api/core";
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
      code: "not_implemented",
      message: `${action}: native engine is not wired yet`,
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

export async function pathStat(path: string): Promise<{ exists: boolean; isFile: boolean; isDir: boolean }> {
  if (!isTauri() || !path) return { exists: false, isFile: false, isDir: false };
  return invoke("path_stat", { path });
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
  if (!isTauri()) return pickBrowser(false);
  const value = await open({ multiple: false, directory: false, filters });
  return typeof value === "string" ? value : null;
}

export async function pickFolder(): Promise<string | null> {
  if (!isTauri()) return null;
  const value = await open({ multiple: false, directory: true });
  return typeof value === "string" ? value : null;
}

export async function pickSave(defaultPath?: string): Promise<string | null> {
  if (!isTauri()) return null;
  const value = await save({ defaultPath, filters: [{ name: "JSON", extensions: ["json"] }] });
  return typeof value === "string" ? value : null;
}

function pickBrowser(folder: boolean): Promise<string | null> {
  if (folder) return Promise.resolve(null);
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

export async function startJob(_config: unknown): Promise<Envelope> {
  return unavailable("start_job");
}

export async function pauseJob(_id: string): Promise<Envelope> {
  return unavailable("pause_job");
}

export async function resumeJob(_id: string): Promise<Envelope> {
  return unavailable("resume_job");
}

export async function cancelJob(_id: string): Promise<Envelope> {
  return unavailable("cancel_job");
}

export async function retryJob(_id: string): Promise<Envelope> {
  return unavailable("retry_job");
}

export async function approveReview(_id: string): Promise<Envelope> {
  return unavailable("approve_review");
}

export async function recalculateReview(_id: string): Promise<Envelope> {
  return unavailable("recalculate_review");
}

export async function generatePreview(_id: string): Promise<Envelope> {
  return unavailable("generate_preview");
}
