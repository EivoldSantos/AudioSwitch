import { invoke } from "@tauri-apps/api/core";
import { isTauri } from "./engine";

export type LogLevel = "DEBUG" | "INFO" | "WARNING" | "ERROR" | "CRITICAL";

export type LogExtra = Record<string, unknown>;

export function logEvent(
  level: LogLevel,
  operation: string,
  stage: string,
  message: string,
  extra: LogExtra = {},
  jobId?: string,
  batchId?: string,
): void {
  if (!isTauri()) {
    const sink = level === "DEBUG" ? console.debug : level === "WARNING" ? console.warn : level === "INFO" ? console.info : console.error;
    sink(`[${operation}/${stage}] ${message}`, extra);
    return;
  }
  void invoke("log_event", {
    level,
    operation,
    stage,
    message,
    extra,
    jobId: jobId ?? null,
    batchId: batchId ?? null,
  });
}

export function installClientLogging(): void {
  window.addEventListener("error", (event) => {
    logEvent("ERROR", "ui", "window.error", event.message, {
      filename: event.filename,
      lineno: event.lineno,
      colno: event.colno,
      stack: event.error instanceof Error ? event.error.stack : undefined,
    });
  });
  window.addEventListener("unhandledrejection", (event) => {
    const reason = event.reason;
    logEvent("ERROR", "ui", "unhandledrejection", reason instanceof Error ? reason.message : String(reason), {
      stack: reason instanceof Error ? reason.stack : undefined,
    });
  });
  logEvent("INFO", "ui", "boot", "WebView2 interface loaded", {
    userAgent: navigator.userAgent,
    language: navigator.language,
  });
}
