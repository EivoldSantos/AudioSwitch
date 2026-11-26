import { defaultConfig, defaultPrefs, type JobConfig, type Locale, type Mode, type Prefs, type QueueItem, type SavedProject } from "./types";

const keys = {
  locale: "audioswitch.locale",
  mode: "audioswitch.mode",
  prefs: "audioswitch.prefs",
  draft: "audioswitch.draft",
  projects: "audioswitch.projects",
  queue: "audioswitch.queue",
};

function read<T>(key: string, fallback: T): T {
  try {
    const raw = localStorage.getItem(key);
    return raw ? (JSON.parse(raw) as T) : fallback;
  } catch {
    return fallback;
  }
}

export function loadLocale(): Locale | null {
  const value = localStorage.getItem(keys.locale);
  return value === "pt" || value === "en" ? value : null;
}

export function saveLocale(locale: Locale): void {
  localStorage.setItem(keys.locale, locale);
}

export function loadMode(): Mode {
  return localStorage.getItem(keys.mode) === "pro" ? "pro" : "simple";
}

export function saveMode(mode: Mode): void {
  localStorage.setItem(keys.mode, mode);
}

export function loadPrefs(): Prefs {
  return { ...defaultPrefs(), ...read(keys.prefs, {}) };
}

export function savePrefs(prefs: Prefs): void {
  localStorage.setItem(keys.prefs, JSON.stringify(prefs));
}

export function loadDraft(): JobConfig {
  const stored = read<Partial<JobConfig>>(keys.draft, {});
  return { ...defaultConfig(), ...stored, schemaVersion: 1 };
}

export function saveDraft(config: JobConfig): void {
  localStorage.setItem(keys.draft, JSON.stringify(config));
}

export function loadProjects(): SavedProject[] {
  return read(keys.projects, []);
}

export function saveProjects(projects: SavedProject[]): void {
  localStorage.setItem(keys.projects, JSON.stringify(projects));
}

export function loadQueue(): QueueItem[] {
  return read(keys.queue, []);
}

export function saveQueue(items: QueueItem[]): void {
  localStorage.setItem(keys.queue, JSON.stringify(items));
}
