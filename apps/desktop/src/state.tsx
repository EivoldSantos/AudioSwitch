import { createContext, useCallback, useContext, useEffect, useMemo, useState, type ReactNode } from "react";
import { configureLogs, isTauri, listJobs, onJobEvent, playableCodecs, setConcurrency, setSessionCaps } from "./engine";
import { t } from "./i18n";
import {
  isStorageMemoryOnly, loadDraft, loadLocale, loadMode, loadPrefs, loadProjects, loadQueue,
  saveDraft, saveLocale, saveMode, savePrefs, saveProjects, saveQueue,
} from "./storage";
import {
  defaultConfig, fileName, HISTORY_STATUSES, suggestOutput, type HistoryItem, type JobConfig,
  type JobStatus, type Locale, type Mode, type Prefs, type ProbeResult, type QueueItem,
  type SavedProject, type Screen, type WizardStep,
} from "./types";

type NoticeMessage = { kind: "error" | "warning" | "info" | "unavailable"; text: string };
type AssignRole = { path: string; asRef?: boolean; asForeign?: boolean };

type AppState = {
  locale: Locale | null;
  mode: Mode;
  screen: Screen;
  step: WizardStep;
  config: JobConfig;
  prefs: Prefs;
  projects: SavedProject[];
  queue: QueueItem[];
  history: HistoryItem[];
  activeJobId: string;
  probeRef: ProbeResult | null;
  probeForeign: ProbeResult | null;
  busy: string;
  notice: NoticeMessage | null;
  assign: string[] | null;
  setLocale: (locale: Locale) => void;
  setMode: (mode: Mode) => void;
  setScreen: (screen: Screen) => void;
  setStep: (step: WizardStep) => void;
  setActiveJobId: (id: string) => void;
  patch: (partial: Partial<JobConfig> | ((current: JobConfig) => Partial<JobConfig>)) => void;
  resetDraft: () => void;
  setPrefs: (prefs: Prefs) => void;
  setProbeRef: (value: ProbeResult | null) => void;
  setProbeForeign: (value: ProbeResult | null) => void;
  setBusy: (value: string) => void;
  say: (notice: NoticeMessage) => void;
  clearNotice: () => void;
  setAssign: (paths: string[] | null) => void;
  applyAssign: (choice: AssignRole) => void;
  saveProject: (name?: string) => void;
  openProject: (id: string) => void;
  forgetProject: (id: string) => void;
  importProject: (config: JobConfig, name: string) => void;
  addDraftToQueue: () => void;
  removeQueue: (id: string) => void;
  moveQueue: (id: string, direction: -1 | 1) => void;
  refreshJobs: () => Promise<void>;
};

const Ctx = createContext<AppState | null>(null);

function asStatus(value: unknown): JobStatus {
  const allowed: JobStatus[] = [
    "draft", "queued", "analyzing", "rendering", "publishing", "cancelling", "paused",
    "completed", "failed", "cancelled", "skipped", "interrupted",
  ];
  return allowed.includes(value as JobStatus) ? value as JobStatus : "queued";
}

function fromNative(row: Record<string, unknown>): QueueItem {
  const config = { ...defaultConfig(), ...((row.config as Partial<JobConfig>) ?? {}) };
  const display = typeof config.displayId === "string" ? config.displayId : "";
  const created = row.createdAt ? new Date(Number(row.createdAt) * 1000).toISOString() : "";
  return {
    id: String(row.id ?? ""),
    name: display || fileName(config.output || config.ref) || String(row.id ?? ""),
    status: asStatus(row.status),
    stage: String(row.stage ?? ""),
    createdAt: created,
    config,
    error: row.error ? String(row.error) : "",
    output: row.output ? String(row.output) : "",
    checkpoint: (row.checkpoint as QueueItem["checkpoint"]) ?? {},
    native: true,
  };
}

function historyFrom(item: QueueItem): HistoryItem {
  const result = item.status === "cancelled" ? "cancelled"
    : item.status === "failed" || item.status === "interrupted" ? "failed"
    : "ok";
  return {
    id: item.id,
    name: item.name,
    finishedAt: item.createdAt,
    result,
    note: item.error || item.output || item.status,
    config: item.config,
  };
}

export function AppProvider({ children }: { children: ReactNode }) {
  const [locale, setLocaleState] = useState<Locale | null>(loadLocale);
  const [mode, setModeState] = useState<Mode>(loadMode);
  const [screen, setScreenState] = useState<Screen>("new");
  const [step, setStep] = useState<WizardStep>("files");
  const [config, setConfig] = useState<JobConfig>(loadDraft);
  const [prefs, setPrefsState] = useState<Prefs>(loadPrefs);
  const [projects, setProjects] = useState<SavedProject[]>(loadProjects);
  const [queue, setQueue] = useState<QueueItem[]>(loadQueue);
  const [history, setHistory] = useState<HistoryItem[]>([]);
  const [activeJobId, setActiveJobId] = useState("");
  const [probeRef, setProbeRef] = useState<ProbeResult | null>(null);
  const [probeForeign, setProbeForeign] = useState<ProbeResult | null>(null);
  const [busy, setBusy] = useState("");
  const [notice, setNotice] = useState<NoticeMessage | null>(null);
  const [assign, setAssign] = useState<string[] | null>(null);

  useEffect(() => { if (locale) document.documentElement.lang = locale === "pt" ? "pt-BR" : "en"; }, [locale]);
  useEffect(() => { saveDraft(config); }, [config]);
  useEffect(() => { saveProjects(projects); }, [projects]);
  useEffect(() => {
    saveQueue(queue.filter((item) => !item.native));
  }, [queue]);

  const say = useCallback((value: NoticeMessage) => setNotice(value), []);
  useEffect(() => {
    if (isStorageMemoryOnly()) {
      say({ kind: "warning", text: t(locale ?? "pt").announce.storageMemory });
    }
  }, [locale, say]);

  const refreshJobs = useCallback(async () => {
    if (!isTauri()) return;
    const listed = await listJobs();
    if (!listed.ok) return;
    const rows = ((listed as { jobs?: Record<string, unknown>[] }).jobs ?? []).map(fromNative);
    setQueue((current) => {
      const drafts = current.filter((item) => !item.native);
      const nativeIds = new Set(rows.map((item) => item.id));
      return [...rows, ...drafts.filter((item) => !nativeIds.has(item.id))];
    });
    setHistory(rows.filter((item) => HISTORY_STATUSES.includes(item.status)).map(historyFrom));
  }, []);

  useEffect(() => {
    void configureLogs(prefs.logLevel, prefs.retentionDays);
  }, [prefs.logLevel, prefs.retentionDays]);

  useEffect(() => {
    void setSessionCaps({ playableCodecs: playableCodecs(), gpu: prefs.gpu });
  }, [prefs.gpu]);

  useEffect(() => {
    void setConcurrency(prefs.concurrency);
    void refreshJobs();
    let unlisten: (() => void) | undefined;
    void onJobEvent(() => { void refreshJobs(); }).then((fn) => { unlisten = fn ?? undefined; });
    const timer = window.setInterval(() => { void refreshJobs(); }, 8000);
    return () => {
      window.clearInterval(timer);
      unlisten?.();
    };
  }, [prefs.concurrency, refreshJobs]);

  const setLocale = useCallback((value: Locale) => {
    saveLocale(value);
    setLocaleState(value);
  }, []);
  const setMode = useCallback((value: Mode) => {
    saveMode(value);
    setModeState(value);
  }, []);
  const setScreen = useCallback((value: Screen) => {
    setScreenState(value);
    setNotice(null);
  }, []);
  const patch = useCallback((partial: Partial<JobConfig> | ((current: JobConfig) => Partial<JobConfig>)) => {
    setConfig((current) => ({ ...current, ...(typeof partial === "function" ? partial(current) : partial) }));
  }, []);
  const resetDraft = useCallback(() => setConfig(defaultConfig()), []);
  const setPrefs = useCallback((value: Prefs) => {
    savePrefs(value);
    setPrefsState(value);
    void setConcurrency(value.concurrency);
    void configureLogs(value.logLevel, value.retentionDays);
  }, []);
  const saveProject = useCallback((name?: string) => {
    const id = crypto.randomUUID();
    const label = name || fileName(config.output || config.ref) || (locale === "en" ? "Untitled" : "Sem nome");
    setProjects((list) => [{ id, name: label, updatedAt: new Date().toISOString(), missing: false, config }, ...list]);
    say({ kind: "info", text: t(locale ?? "pt").announce.draft });
  }, [config, locale, say]);
  const openProject = useCallback((id: string) => {
    const found = projects.find((item) => item.id === id);
    if (!found) return;
    setConfig(found.config);
    setStep("files");
    setScreenState("new");
  }, [projects]);
  const forgetProject = useCallback((id: string) => {
    setProjects((list) => list.filter((item) => item.id !== id));
  }, []);
  const importProject = useCallback((next: JobConfig, name: string) => {
    const id = crypto.randomUUID();
    setProjects((list) => [{ id, name, updatedAt: new Date().toISOString(), missing: false, config: next }, ...list]);
    setConfig(next);
    setStep("review");
    setScreenState("new");
  }, []);
  const addDraftToQueue = useCallback(() => {
    const id = crypto.randomUUID();
    const name = fileName(config.output || config.ref) || id.slice(0, 8);
    setQueue((list) => [...list, { id, name, status: "draft", stage: "draft", createdAt: new Date().toISOString(), config }]);
    setScreenState("queue");
  }, [config]);
  const removeQueue = useCallback((id: string) => {
    setQueue((list) => list.filter((item) => item.id !== id || item.native));
  }, []);
  const moveQueue = useCallback((id: string, direction: -1 | 1) => {
    setQueue((list) => {
      const index = list.findIndex((item) => item.id === id);
      const next = index + direction;
      if (index < 0 || next < 0 || next >= list.length) return list;
      if (list[index].native || list[next].native) return list;
      const copy = list.slice();
      [copy[index], copy[next]] = [copy[next], copy[index]];
      return copy;
    });
  }, []);
  const applyAssign = useCallback((choice: AssignRole) => {
    setConfig((current) => {
      const patching: Partial<JobConfig> = {};
      if (choice.asRef) {
        patching.ref = choice.path;
        if (!current.output) patching.output = suggestOutput(choice.path);
      }
      if (choice.asForeign) patching.foreign = choice.path;
      return { ...current, ...patching };
    });
    setAssign((paths) => {
      const rest = (paths ?? []).filter((item) => item !== choice.path);
      return rest.length ? rest : null;
    });
  }, []);

  const value = useMemo<AppState>(() => ({
    locale, mode, screen, step, config, prefs, projects, queue, history, activeJobId, probeRef, probeForeign, busy, notice, assign,
    setLocale, setMode, setScreen, setStep, setActiveJobId, patch, resetDraft, setPrefs, setProbeRef, setProbeForeign, setBusy,
    say, clearNotice: () => setNotice(null), setAssign, applyAssign, saveProject, openProject, forgetProject,
    importProject, addDraftToQueue, removeQueue, moveQueue, refreshJobs,
  }), [locale, mode, screen, step, config, prefs, projects, queue, history, activeJobId, probeRef, probeForeign, busy, notice, assign,
    setLocale, setMode, setScreen, patch, resetDraft, setPrefs, say, applyAssign, saveProject, openProject,
    forgetProject, importProject, addDraftToQueue, removeQueue, moveQueue, refreshJobs]);

  return <Ctx.Provider value={value}>{children}</Ctx.Provider>;
}

export function useApp(): AppState {
  const value = useContext(Ctx);
  if (!value) throw new Error("AppProvider missing");
  return value;
}
