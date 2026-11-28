import { fileName, type JobConfig, type JobStatus, type QueueItem } from "./types";

const WAV_BYTES_PER_SEC = 48_000 * 2 * 2;
const MATCH_RATIO = 0.28;
const CACHE_MATCH_SECONDS = 8;
const AUDIO_RATIO = 0.075;
const MUX_BYTES_PER_SEC = 16_000_000;
const OVERHEAD_SECONDS = 25;
const FALLBACK_FRESH_SECONDS = 22 * 60;
const FALLBACK_CACHE_SECONDS = 8 * 60;

export const EPISODE_CODE = /S\d{2}E\d{2}/i;

export type SizePlan = {
  outputBytes: number;
  workBytes: number;
  durationSeconds: number;
  fileCount: number;
  jobSeconds: number;
  totalSeconds: number;
};

export function parseBitrateKbps(value: string): number {
  const trimmed = value.trim().toLowerCase();
  const n = Number.parseFloat(trimmed);
  if (!Number.isFinite(n) || n <= 0) return 192;
  if (trimmed.endsWith("m")) return n * 1000;
  if (trimmed.endsWith("k")) return n;
  if (n > 10_000) return n / 1000;
  return n;
}

export function extraAudioBytes(input: {
  durationSeconds: number;
  foreignTrackCount: number;
  muxBitrate: string;
  upmixEnabled: boolean;
  upmixKeepStereo: boolean;
  upmixBitrate: number;
  upmixForeignCount: number;
  upmixRefCount: number;
}): number {
  const duration = Math.max(0, input.durationSeconds);
  const aacBytes = (parseBitrateKbps(input.muxBitrate) * 1000 * duration) / 8;
  const surroundBytes = (Math.max(0, input.upmixBitrate) * 1000 * duration) / 8;
  let aacTracks = Math.max(0, input.foreignTrackCount);
  let surroundTracks = 0;
  if (input.upmixEnabled) {
    surroundTracks = Math.max(0, input.upmixForeignCount) + Math.max(0, input.upmixRefCount);
    if (!input.upmixKeepStereo) {
      aacTracks = Math.max(0, aacTracks - Math.max(0, input.upmixForeignCount));
    }
  }
  return aacTracks * aacBytes + surroundTracks * surroundBytes;
}

export function workAudioBytes(durationSeconds: number, foreignTrackCount: number): number {
  const foreign = Math.max(1, foreignTrackCount);
  return Math.max(0, durationSeconds) * WAV_BYTES_PER_SEC * (1 + foreign * 2);
}

export function estimateJobSeconds(input: {
  durationSeconds: number;
  outputBytes: number;
  useCache: boolean;
}): number {
  if (!(input.durationSeconds > 0) && !(input.outputBytes > 0)) {
    return input.useCache ? FALLBACK_CACHE_SECONDS : FALLBACK_FRESH_SECONDS;
  }
  const match = input.useCache
    ? CACHE_MATCH_SECONDS
    : Math.max(30, input.durationSeconds * MATCH_RATIO);
  const audio = Math.max(10, input.durationSeconds * AUDIO_RATIO);
  const mux = input.outputBytes > 0
    ? input.outputBytes / MUX_BYTES_PER_SEC
    : Math.max(20, input.durationSeconds * 0.04);
  return OVERHEAD_SECONDS + match + audio + mux;
}

export function remainingFromProgress(elapsedSeconds: number, percent: number): number | null {
  if (!(percent >= 5) || !(elapsedSeconds >= 15)) return null;
  const p = Math.min(99.4, percent) / 100;
  return elapsedSeconds * (1 - p) / p;
}

export function scheduleRemaining(jobRemainings: number[], concurrency: number): number {
  return Math.max(0, ...finishTimes(jobRemainings.map((remaining) => ({ remaining, running: false })), concurrency));
}

export function finishTimes(
  jobs: { remaining: number; running: boolean }[],
  concurrency: number,
): number[] {
  const slots = Math.max(1, Math.floor(concurrency) || 1);
  const freeAt = Array.from({ length: slots }, () => 0);
  const result = jobs.map(() => 0);
  const running = jobs.map((job, index) => job.running ? index : -1).filter((index) => index >= 0);
  const waiting = jobs.map((job, index) => job.running ? -1 : index).filter((index) => index >= 0);
  for (const index of [...running, ...waiting]) {
    let slot = 0;
    for (let s = 1; s < slots; s += 1) if (freeAt[s] < freeAt[slot]) slot = s;
    result[index] = freeAt[slot] + Math.max(0, jobs[index].remaining);
    freeAt[slot] = result[index];
  }
  return result;
}

export function formatBytes(bytes: number, locale: "pt" | "en"): string {
  const nf = new Intl.NumberFormat(locale === "pt" ? "pt-BR" : "en", {
    maximumFractionDigits: bytes >= 10_000_000_000 ? 1 : 2,
  });
  if (bytes >= 1_000_000_000) return `${nf.format(bytes / 1_000_000_000)} GB`;
  const mb = new Intl.NumberFormat(locale === "pt" ? "pt-BR" : "en", { maximumFractionDigits: 0 });
  return `${mb.format(bytes / 1_000_000)} MB`;
}

export function formatEta(seconds: number, locale: "pt" | "en"): string {
  if (!Number.isFinite(seconds) || seconds < 0) return "—";
  const total = Math.round(seconds);
  const h = Math.floor(total / 3600);
  const m = Math.floor((total % 3600) / 60);
  const s = total % 60;
  if (locale === "pt") {
    if (h > 0) return m > 0 ? `${h} h ${m} min` : `${h} h`;
    if (m > 0) return m < 5 && s >= 15 ? `${m} min ${s} s` : `${m} min`;
    return `${s} s`;
  }
  if (h > 0) return m > 0 ? `${h}h ${m}m` : `${h}h`;
  if (m > 0) return m < 5 && s >= 15 ? `${m}m ${s}s` : `${m}m`;
  return `${s}s`;
}

export function extraAudioFromConfig(config: JobConfig, durationSeconds: number): number {
  const foreignTrackCount = config.outputTracks.filter((item) => item.role === "foreign").length;
  return extraAudioBytes({
    durationSeconds,
    foreignTrackCount,
    muxBitrate: config.muxBitrate,
    upmixEnabled: config.upmixEnabled,
    upmixKeepStereo: config.upmixKeepStereo,
    upmixBitrate: config.upmixBitrate,
    upmixForeignCount: config.upmixTracks.filter((item) => item.role === "foreign").length,
    upmixRefCount: config.upmixTracks.filter((item) => item.role === "ref").length,
  });
}

export function workAudioFromConfig(config: JobConfig, durationSeconds: number): number {
  const foreignTrackCount = config.outputTracks.filter((item) => item.role === "foreign").length;
  return workAudioBytes(durationSeconds, foreignTrackCount);
}

export function planFromSizes(
  refBytes: number[],
  durationSeconds: number,
  config: JobConfig,
  concurrency: number,
): SizePlan {
  const fileCount = Math.max(1, refBytes.length);
  const extraEach = extraAudioFromConfig(config, durationSeconds);
  const outputBytes = refBytes.reduce((sum, bytes) => sum + Math.max(0, bytes) + extraEach, 0);
  const workEach = workAudioFromConfig(config, durationSeconds);
  const outputEach = fileCount > 0 ? outputBytes / fileCount : 0;
  const jobSeconds = estimateJobSeconds({
    durationSeconds,
    outputBytes: outputEach,
    useCache: config.useCache,
  });
  return {
    outputBytes,
    workBytes: workEach * Math.min(fileCount, Math.max(1, concurrency)),
    durationSeconds,
    fileCount,
    jobSeconds,
    totalSeconds: scheduleRemaining(Array.from({ length: fileCount }, () => jobSeconds), concurrency),
  };
}

export function batchKey(config: Pick<JobConfig, "batchId" | "outputDir" | "refDir" | "foreignDir" | "displayId">): string | null {
  const id = config.batchId?.trim();
  if (id) return id;
  if (config.outputDir && config.refDir && config.foreignDir && config.displayId && EPISODE_CODE.test(config.displayId)) {
    return `dirs:${config.outputDir}|${config.refDir}|${config.foreignDir}`;
  }
  return null;
}

export function batchLabel(items: QueueItem[]): string {
  if (items.length === 0) return "";
  const folder = fileName(items[0]?.config.outputDir || items[0]?.config.refDir || "");
  const seasons = new Set(
    items
      .map((item) => item.config.displayId?.match(/S\d{2}/i)?.[0]?.toUpperCase())
      .filter((value): value is string => Boolean(value)),
  );
  const season = seasons.size === 1 ? [...seasons][0] : "";
  if (folder && season) return `${folder} · ${season}`;
  return folder || season || items[0]?.config.displayId || items[0]?.name || "";
}

export function groupQueueItems<T>(items: T[], keyOf: (item: T) => string | null): { key: string | null; items: T[] }[] {
  const groups: { key: string | null; items: T[] }[] = [];
  const index = new Map<string, number>();
  for (const item of items) {
    const key = keyOf(item);
    if (!key) {
      groups.push({ key: null, items: [item] });
      continue;
    }
    const at = index.get(key);
    if (at === undefined) {
      index.set(key, groups.length);
      groups.push({ key, items: [item] });
    } else {
      groups[at].items.push(item);
    }
  }
  return groups;
}

const ACTIVE: JobStatus[] = ["queued", "analyzing", "rendering", "publishing", "cancelling", "paused"];

export function jobRemainingSeconds(input: {
  status: JobStatus;
  percent: number | null;
  elapsedSeconds: number;
  heuristicSeconds: number;
}): number | null {
  if (!ACTIVE.includes(input.status)) return null;
  if (input.status === "cancelling") return 0;
  const live = input.percent === null
    ? null
    : remainingFromProgress(input.elapsedSeconds, input.percent);
  if (live !== null) return live;
  if (input.status === "paused") return input.heuristicSeconds;
  if (input.percent !== null && input.percent > 0 && input.percent < 5) {
    return input.heuristicSeconds * (1 - input.percent / 100);
  }
  return input.heuristicSeconds;
}

export function typicalJobSeconds(items: QueueItem[], useCache: boolean): number {
  const samples = items
    .map((item) => item.checkpoint?.profile?.totalMs)
    .filter((ms): ms is number => typeof ms === "number" && ms > 30_000);
  if (samples.length > 0) {
    const sorted = [...samples].sort((a, b) => a - b);
    return sorted[Math.floor(sorted.length / 2)] / 1000;
  }
  return useCache ? FALLBACK_CACHE_SECONDS : FALLBACK_FRESH_SECONDS;
}
