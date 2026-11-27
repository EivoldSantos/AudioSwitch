import { defaultConfig, defaultPrefs, type JobConfig, type Locale, type Mode, type Prefs, type QueueItem, type SavedProject } from "./types";

const SCHEMA = 2;
const keys = {
  locale: "audioswitch.locale",
  mode: "audioswitch.mode",
  prefs: "audioswitch.prefs",
  draft: "audioswitch.draft",
  projects: "audioswitch.projects",
  queue: "audioswitch.queue",
  schema: "audioswitch.schema",
};

const memory = new Map<string, string>();
let memoryOnly = false;
let migrated = false;

function switchToMemory(): void {
  memoryOnly = true;
}

export function isStorageMemoryOnly(): boolean {
  return memoryOnly;
}

function backendGet(key: string): string | null {
  if (memoryOnly) return memory.get(key) ?? null;
  try {
    return localStorage.getItem(key);
  } catch {
    switchToMemory();
    return memory.get(key) ?? null;
  }
}

function backendSet(key: string, value: string): void {
  if (memoryOnly) {
    memory.set(key, value);
    return;
  }
  try {
    localStorage.setItem(key, value);
  } catch {
    switchToMemory();
    memory.set(key, value);
  }
}

function backendRemove(key: string): void {
  if (memoryOnly) {
    memory.delete(key);
    return;
  }
  try {
    localStorage.removeItem(key);
  } catch {
    switchToMemory();
    memory.delete(key);
  }
}

function migrate(): void {
  if (migrated) return;
  migrated = true;
  try {
    const current = Number(backendGet(keys.schema) || "1");
    if (current === SCHEMA) return;
    if (current < 2) {
      const draft = read<Partial<JobConfig>>(keys.draft, {});
      if (draft && typeof draft === "object") write(keys.draft, { ...defaultConfig(), ...draft, schemaVersion: 1 });
    }
    backendSet(keys.schema, String(SCHEMA));
  } catch {
    switchToMemory();
  }
}

function ensure(): void {
  migrate();
}

function read<T>(key: string, fallback: T): T {
  ensure();
  try {
    const raw = backendGet(key);
    if (!raw) return fallback;
    return JSON.parse(raw) as T;
  } catch {
    return fallback;
  }
}

function readRaw(key: string): string | null {
  ensure();
  return backendGet(key);
}

function write(key: string, value: unknown): void {
  ensure();
  backendSet(key, JSON.stringify(value));
}

export function loadLocale(): Locale | null {
  const value = readRaw(keys.locale);
  return value === "pt" || value === "en" ? value : null;
}

export function saveLocale(locale: Locale): void {
  ensure();
  backendSet(keys.locale, locale);
}

export function loadMode(): Mode {
  return readRaw(keys.mode) === "pro" ? "pro" : "simple";
}

export function saveMode(mode: Mode): void {
  ensure();
  backendSet(keys.mode, mode);
}

export function loadPrefs(): Prefs {
  const stored = read<Partial<Prefs>>(keys.prefs, {});
  const defaults = defaultPrefs();
  const gpu = { ...defaults.gpu, ...(stored.gpu ?? {}) };
  if (gpu.memoryBudget !== "light" && gpu.memoryBudget !== "balanced" && gpu.memoryBudget !== "max") {
    gpu.memoryBudget = "light";
  }
  return { ...defaults, ...stored, gpu };
}

export function savePrefs(prefs: Prefs): void {
  write(keys.prefs, prefs);
}

export function loadDraft(): JobConfig {
  const stored = read<Partial<JobConfig>>(keys.draft, {});
  return { ...defaultConfig(), ...stored, schemaVersion: 1 };
}

export function saveDraft(config: JobConfig): void {
  write(keys.draft, config);
}

export function loadProjects(): SavedProject[] {
  const stored = read<SavedProject[]>(keys.projects, []);
  return Array.isArray(stored) ? stored.filter((item) => item && typeof item.id === "string" && item.config) : [];
}

export function saveProjects(projects: SavedProject[]): void {
  write(keys.projects, projects);
}

export function loadQueue(): QueueItem[] {
  const stored = read<QueueItem[]>(keys.queue, []);
  return Array.isArray(stored) ? stored.filter((item) => item && typeof item.id === "string") : [];
}

export function saveQueue(items: QueueItem[]): void {
  write(keys.queue, items);
}

export function resetBrokenStorage(): void {
  ensure();
  for (const key of Object.values(keys)) {
    backendRemove(key);
  }
}
