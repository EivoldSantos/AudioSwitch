import { createContext, useCallback, useContext, useEffect, useMemo, useState, type ReactNode } from "react";
import { t } from "./i18n";
import {
  loadDraft, loadLocale, loadMode, loadPrefs, loadProjects, loadQueue,
  saveDraft, saveLocale, saveMode, savePrefs, saveProjects, saveQueue,
} from "./storage";
import {
  defaultConfig, fileName, suggestOutput, type JobConfig, type Locale, type Mode, type Prefs,
  type ProbeResult, type QueueItem, type SavedProject, type Screen, type WizardStep,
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
  probeRef: ProbeResult | null;
  probeForeign: ProbeResult | null;
  busy: string;
  notice: NoticeMessage | null;
  assign: string[] | null;
  setLocale: (locale: Locale) => void;
  setMode: (mode: Mode) => void;
  setScreen: (screen: Screen) => void;
  setStep: (step: WizardStep) => void;
  patch: (partial: Partial<JobConfig>) => void;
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
};

const Ctx = createContext<AppState | null>(null);

export function AppProvider({ children }: { children: ReactNode }) {
  const [locale, setLocaleState] = useState<Locale | null>(loadLocale);
  const [mode, setModeState] = useState<Mode>(loadMode);
  const [screen, setScreenState] = useState<Screen>("new");
  const [step, setStep] = useState<WizardStep>("files");
  const [config, setConfig] = useState<JobConfig>(loadDraft);
  const [prefs, setPrefsState] = useState<Prefs>(loadPrefs);
  const [projects, setProjects] = useState<SavedProject[]>(loadProjects);
  const [queue, setQueue] = useState<QueueItem[]>(loadQueue);
  const [probeRef, setProbeRef] = useState<ProbeResult | null>(null);
  const [probeForeign, setProbeForeign] = useState<ProbeResult | null>(null);
  const [busy, setBusy] = useState("");
  const [notice, setNotice] = useState<NoticeMessage | null>(null);
  const [assign, setAssign] = useState<string[] | null>(null);

  useEffect(() => { if (locale) document.documentElement.lang = locale === "pt" ? "pt-BR" : "en"; }, [locale]);
  useEffect(() => { saveDraft(config); }, [config]);
  useEffect(() => { saveProjects(projects); }, [projects]);
  useEffect(() => { saveQueue(queue); }, [queue]);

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
  const patch = useCallback((partial: Partial<JobConfig>) => {
    setConfig((current) => ({ ...current, ...partial }));
  }, []);
  const resetDraft = useCallback(() => setConfig(defaultConfig()), []);
  const setPrefs = useCallback((value: Prefs) => {
    savePrefs(value);
    setPrefsState(value);
  }, []);
  const say = useCallback((value: NoticeMessage) => setNotice(value), []);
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
    setQueue((list) => list.filter((item) => item.id !== id));
  }, []);
  const moveQueue = useCallback((id: string, direction: -1 | 1) => {
    setQueue((list) => {
      const index = list.findIndex((item) => item.id === id);
      const next = index + direction;
      if (index < 0 || next < 0 || next >= list.length) return list;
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
    locale, mode, screen, step, config, prefs, projects, queue, probeRef, probeForeign, busy, notice, assign,
    setLocale, setMode, setScreen, setStep, patch, resetDraft, setPrefs, setProbeRef, setProbeForeign, setBusy,
    say, clearNotice: () => setNotice(null), setAssign, applyAssign, saveProject, openProject, forgetProject,
    importProject, addDraftToQueue, removeQueue, moveQueue,
  }), [locale, mode, screen, step, config, prefs, projects, queue, probeRef, probeForeign, busy, notice, assign,
    setLocale, setMode, setScreen, patch, resetDraft, setPrefs, say, applyAssign, saveProject, openProject,
    forgetProject, importProject, addDraftToQueue, removeQueue, moveQueue]);

  return <Ctx.Provider value={value}>{children}</Ctx.Provider>;
}

export function useApp(): AppState {
  const value = useContext(Ctx);
  if (!value) throw new Error("AppProvider missing");
  return value;
}
