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

function read<T>(key: string, fallback: T): T {
  try {
    const raw = localStorage.getItem(key);
    if (!raw) return fallback;
    return JSON.parse(raw) as T;
  } catch {
    return fallback;
  }
}

function write(key: string, value: unknown): void {
  try {
    localStorage.setItem(key, JSON.stringify(value));
  } catch {
    /* quota or private mode */
  }
}

function migrate(): void {
  const current = Number(localStorage.getItem(keys.schema) || "1");
  if (current === SCHEMA) return;
  if (current < 2) {
    const draft = read<Partial<JobConfig>>(keys.draft, {});
    if (draft && typeof draft === "object") write(keys.draft, { ...defaultConfig(), ...draft, schemaVersion: 1 });
  }
  try {
    localStorage.setItem(keys.schema, String(SCHEMA));
  } catch {
    /* ignore */
  }
}

migrate();

export function loadLocale(): Locale | null {
  const value = localStorage.getItem(keys.locale);
  return value === "pt" || value === "en" ? value : null;
}

export function saveLocale(locale: Locale): void {
  try {
    localStorage.setItem(keys.locale, locale);
  } catch {
    /* ignore */
  }
}

export function loadMode(): Mode {
  return localStorage.getItem(keys.mode) === "pro" ? "pro" : "simple";
}

export function saveMode(mode: Mode): void {
  try {
    localStorage.setItem(keys.mode, mode);
  } catch {
    /* ignore */
  }
}

export function loadPrefs(): Prefs {
  const stored = read<Partial<Prefs>>(keys.prefs, {});
  return { ...defaultPrefs(), ...stored };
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
  for (const key of Object.values(keys)) {
    try {
      localStorage.removeItem(key);
    } catch {
      /* ignore */
    }
  }
}
