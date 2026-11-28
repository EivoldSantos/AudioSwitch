export type Locale = "pt" | "en";
export type Mode = "simple" | "pro";
export type Screen =
  | "new"
  | "queue"
  | "projects"
  | "history"
  | "diagnostics"
  | "settings"
  | "licenses";
export type WizardStep = "files" | "tracks" | "output" | "review";
export type JobKind = "single" | "batch";

export type Stream = {
  index: number;
  type: string;
  codec: string;
  channels?: number;
  channelLayout?: string;
  language: string | null;
  title: string | null;
};

export type TrackRole = "ref" | "foreign";

export type SelectedTrack = {
  role: TrackRole;
  index: number;
};

export type TrackMeta = {
  role: TrackRole;
  index: number;
  language?: string;
  title?: string;
};

export type ProbeOk = {
  schemaVersion: 1;
  ok: true;
  durationSeconds: number | null;
  format: string;
  chapterCount: number;
  streams: Stream[];
};

export type ProbeErr = {
  schemaVersion: 1;
  ok: false;
  error: { code: string; message: string };
};

export type ProbeResult = ProbeOk | ProbeErr;

export type Envelope =
  | { schemaVersion: 1; ok: true; [key: string]: unknown }
  | { schemaVersion: 1; ok: false; error: { code: string; message: string } };

export type JobConfig = {
  schemaVersion: 1;
  kind: JobKind;
  ref: string;
  foreign: string;
  output: string;
  subtitle: string;
  refDir: string;
  foreignDir: string;
  outputDir: string;
  overwrite: boolean;
  refLang: string;
  foreignLang: string;
  refStreamIdx: string;
  foreignStreamIdx: string;
  foreignTracks: string;
  diagnosticTracks: SelectedTrack[];
  outputTracks: SelectedTrack[];
  trackMeta: TrackMeta[];
  upmixEnabled: boolean;
  upmixKeepStereo: boolean;
  upmixCodec: "ac3" | "eac3" | "aac" | "flac";
  upmixBitrate: number;
  upmixTracks: SelectedTrack[];
  skipDiagnostic: boolean;
  autoDetect: boolean;
  outputAudio: string;
  outputCsv: string;
  qcDir: string;
  noSubtitles: boolean;
  sceneThreshold: number;
  matchThreshold: number;
  similarityThreshold: number;
  forceSyncPoints: string;
  forceSyncOnly: boolean;
  precise: boolean;
  keepAspect: boolean;
  uniformInterval: number;
  uniformRefAspect: string;
  uniformForeignAspect: string;
  uniformCropCenter: number;
  uniformMatchThreshold: number;
  uniformMinVariance: number;
  uniformMinBlur: number;
  uniformMinEdges: number;
  dbThreshold: number;
  minSegmentDuration: number;
  firstSegmentAdjust: number;
  lastSegmentAdjust: number;
  muxCodec: string;
  muxBitrate: string;
  cleanTrackNames: boolean;
  extractAudio: boolean;
  extractSubtitles: boolean;
  deleteAfterExtract: boolean;
  useCache: boolean;
  lowMemory: boolean;
  maxWorkers: number;
  reviewBeforeRender: boolean;
  pauseAfter?: string;
  displayId?: string;
  batchId?: string;
  hwaccel: "inherit" | GpuMode;
  gpuAdapter: string | null;
  requireGpu: boolean;
  fastAnalysis: boolean;
  gpuCompare: boolean;
};

export type LogLevel = "DEBUG" | "INFO" | "WARNING" | "ERROR" | "CRITICAL";

export type GpuMode = "auto" | "cpu" | "gpu";

export type GpuMemoryBudget = "light" | "balanced" | "max";

export type GpuPrefs = {
  mode: GpuMode;
  adapter: string | null;
  batterySaver: boolean;
  sessionsPerAdapter: number | null;
  preview: boolean;
  fastAnalysis: boolean;
  gpuCompare: boolean;
  memoryBudget: GpuMemoryBudget;
};

export type Prefs = {
  concurrency: number;
  retentionDays: number;
  cachePath: string;
  logLevel: LogLevel;
  gpu: GpuPrefs;
};

export type SavedProject = {
  id: string;
  name: string;
  updatedAt: string;
  missing: boolean;
  config: JobConfig;
};

export type JobStatus =
  | "draft"
  | "queued"
  | "analyzing"
  | "rendering"
  | "publishing"
  | "cancelling"
  | "paused"
  | "completed"
  | "failed"
  | "cancelled"
  | "skipped"
  | "interrupted";

export type Anchor = {
  ref: number;
  foreign: number;
  origin?: string;
  refFrame?: string;
  foreignFrame?: string;
  score?: number;
};

export type Segment = {
  index: number;
  refStart: number;
  refEnd: number;
  foreignStart: number;
  foreignEnd: number;
  refDuration?: number;
  foreignDuration?: number;
  speedFactor?: number;
  diffPercent?: number | null;
};

export type JobCheckpoint = {
  anchors?: Anchor[];
  segments?: Segment[];
  audio?: { refStart: number; refEnd: number; foreignStart: number; foreignEnd: number };
  cache?: string;
  clips?: { start: number; duration: number }[];
  published?: boolean;
  warnings?: { code?: string; message?: string }[];
  profile?: { totalMs?: number; stages?: Record<string, number> };
  hw?: {
    ref?: { backend?: string; adapter?: string; reason?: string };
    foreign?: { backend?: string; adapter?: string; reason?: string };
  };
};

export type QueueItem = {
  id: string;
  name: string;
  status: JobStatus;
  stage: string;
  createdAt: string;
  config: JobConfig;
  error?: string;
  output?: string;
  checkpoint?: JobCheckpoint;
  native?: boolean;
};

export type HistoryItem = {
  id: string;
  name: string;
  finishedAt: string;
  result: "ok" | "failed" | "cancelled";
  note: string;
  config?: JobConfig;
};

export const defaultConfig = (): JobConfig => ({
  schemaVersion: 1,
  kind: "single",
  ref: "",
  foreign: "",
  output: "",
  subtitle: "",
  refDir: "",
  foreignDir: "",
  outputDir: "",
  overwrite: false,
  refLang: "eng",
  foreignLang: "",
  refStreamIdx: "",
  foreignStreamIdx: "",
  foreignTracks: "primary",
  diagnosticTracks: [],
  outputTracks: [],
  trackMeta: [],
  upmixEnabled: false,
  upmixKeepStereo: true,
  upmixCodec: "eac3",
  upmixBitrate: 640,
  upmixTracks: [],
  skipDiagnostic: false,
  autoDetect: true,
  outputAudio: "",
  outputCsv: "",
  qcDir: "",
  noSubtitles: false,
  sceneThreshold: 0.25,
  matchThreshold: 0.7,
  similarityThreshold: 4,
  forceSyncPoints: "",
  forceSyncOnly: false,
  precise: false,
  keepAspect: false,
  uniformInterval: 0,
  uniformRefAspect: "",
  uniformForeignAspect: "",
  uniformCropCenter: 0.7,
  uniformMatchThreshold: 0.7,
  uniformMinVariance: 150,
  uniformMinBlur: 40,
  uniformMinEdges: 300,
  dbThreshold: -40,
  minSegmentDuration: 5,
  firstSegmentAdjust: 0,
  lastSegmentAdjust: 0,
  muxCodec: "aac",
  muxBitrate: "192k",
  cleanTrackNames: false,
  extractAudio: false,
  extractSubtitles: false,
  deleteAfterExtract: false,
  useCache: true,
  lowMemory: false,
  maxWorkers: 0,
  reviewBeforeRender: false,
  hwaccel: "inherit",
  gpuAdapter: null,
  requireGpu: false,
  fastAnalysis: false,
  gpuCompare: false,
});

export const defaultPrefs = (): Prefs => ({
  concurrency: 1,
  retentionDays: 30,
  cachePath: "",
  logLevel: "INFO",
  gpu: {
    mode: "auto",
    adapter: null,
    batterySaver: true,
    sessionsPerAdapter: null,
    preview: true,
    fastAnalysis: false,
    gpuCompare: false,
    memoryBudget: "light",
  },
});

export function suggestOutput(refPath: string): string {
  if (!refPath) return "";
  const slash = Math.max(refPath.lastIndexOf("\\"), refPath.lastIndexOf("/"));
  const dir = slash >= 0 ? refPath.slice(0, slash + 1) : "";
  const file = slash >= 0 ? refPath.slice(slash + 1) : refPath;
  const dot = file.lastIndexOf(".");
  const stem = dot > 0 ? file.slice(0, dot) : file;
  return `${dir}${stem}_synced.mkv`;
}

export function fileName(path: string): string {
  if (!path) return "";
  const slash = Math.max(path.lastIndexOf("\\"), path.lastIndexOf("/"));
  return slash >= 0 ? path.slice(slash + 1) : path;
}

export function joinMedia(dir: string, name: string): string {
  if (!name) return dir;
  if (!dir) return name;
  const trimmed = dir.replace(/[\\/]+$/, "");
  const sep = trimmed.includes("\\") || /^[A-Za-z]:/.test(trimmed) ? "\\" : "/";
  return `${trimmed}${sep}${name}`;
}

export function hasAdvancedOptions(config: JobConfig): boolean {
  const d = defaultConfig();
  const keys: (keyof JobConfig)[] = [
    "sceneThreshold", "matchThreshold", "similarityThreshold", "forceSyncPoints",
    "forceSyncOnly", "precise", "keepAspect", "uniformInterval", "uniformRefAspect",
    "uniformForeignAspect", "uniformCropCenter", "uniformMatchThreshold",
    "uniformMinVariance", "uniformMinBlur", "uniformMinEdges", "dbThreshold",
    "minSegmentDuration", "firstSegmentAdjust", "lastSegmentAdjust", "muxCodec",
    "muxBitrate", "cleanTrackNames", "extractAudio", "extractSubtitles",
    "deleteAfterExtract", "useCache", "lowMemory", "maxWorkers", "qcDir",
    "outputAudio", "outputCsv", "hwaccel", "fastAnalysis", "gpuCompare",
  ];
  return keys.some((key) => config[key] !== d[key]);
}

export function isVideoPath(path: string): boolean {
  return /\.(mkv|mp4|avi|mov|ts|webm)$/i.test(path);
}

export function isSubtitlePath(path: string): boolean {
  return /\.(srt|ass|ssa)$/i.test(path);
}

export function formatTimecode(seconds: number): string {
  if (!Number.isFinite(seconds)) return "—";
  const s = Math.max(0, seconds);
  const h = Math.floor(s / 3600);
  const m = Math.floor((s % 3600) / 60);
  const whole = Math.floor(s % 60);
  const ms = Math.round((s % 1) * 1000);
  const pad = (n: number, w = 2) => String(n).padStart(w, "0");
  return `${pad(h)}:${pad(m)}:${pad(whole)}.${pad(ms, 3)}`;
}

export function stageProgress(status: JobStatus, stage: string): number | null {
  if (status === "completed" || status === "skipped") return 100;
  if (status === "queued" || status === "draft") return 0;
  if (status === "cancelling") return null;
  const map: Record<string, number> = {
    queued: 0,
    prepare: 8,
    probe: 12,
    tracks: 20,
    matching: 48,
    audio: 72,
    mux: 90,
    done: 100,
  };
  return map[stage] ?? (status === "paused" ? 50 : null);
}

export const HISTORY_STATUSES: JobStatus[] = ["completed", "failed", "cancelled", "skipped", "interrupted"];
export const ACTIVE_STATUSES: JobStatus[] = ["queued", "analyzing", "rendering", "publishing", "cancelling", "paused"];
