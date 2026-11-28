import { ISO_639_2_ALIASES, isoLanguage } from "./iso-639-2";
import type { JobConfig, Locale, ProbeOk, ProbeResult, Stream, TrackMeta } from "./types";

export type TrackRole = "ref" | "foreign";

export type SelectedTrack = {
  role: TrackRole;
  index: number;
};

export function audioStreams(probe: ProbeResult | null | undefined): Stream[] {
  if (!probe || !probe.ok) return [];
  return probe.streams.filter((stream) => stream.type === "audio");
}

export function sameTrack(a: SelectedTrack, b: SelectedTrack): boolean {
  return a.role === b.role && a.index === b.index;
}

export function hasTrack(list: SelectedTrack[] | undefined, role: TrackRole, index: number): boolean {
  return (list ?? []).some((item) => item.role === role && item.index === index);
}

export function toggleTrack(list: SelectedTrack[] | undefined, role: TrackRole, index: number): SelectedTrack[] {
  const current = list ?? [];
  if (hasTrack(current, role, index)) return current.filter((item) => !(item.role === role && item.index === index));
  return [...current, { role, index }];
}

export function normalizeLanguageCode(raw: string | null | undefined): string {
  let value = (raw ?? "").trim().toLowerCase();
  if (!value || value === "und" || value === "unk" || value === "unknown") return "";
  const dash = value.indexOf("-");
  if (dash === 2) value = value.slice(0, 2);
  if (value.length === 2 || value.length === 3) return ISO_639_2_ALIASES[value] ?? (value.length === 3 ? value : "");
  return "";
}

export function languageCode(stream: Stream): string {
  return normalizeLanguageCode(stream.language);
}

export function languageLabel(stream: Stream, locale: Locale, unnamed: string): string {
  const code = languageCode(stream);
  if (!code) return unnamed;
  const item = isoLanguage(code);
  if (!item) return code.toUpperCase();
  return locale === "en" ? item.en : item.pt;
}

export function upsertTrackMeta(
  list: TrackMeta[] | undefined,
  role: TrackRole,
  index: number,
  patch: Partial<Pick<TrackMeta, "language" | "title">>,
): TrackMeta[] {
  const current = [...(list ?? [])];
  const found = current.findIndex((item) => item.role === role && item.index === index);
  const previous = found >= 0 ? current[found] : { role, index };
  const next = { ...previous, ...patch };
  if (found >= 0) current[found] = next;
  else current.push(next);
  return current;
}

export function pruneTrackMeta(list: TrackMeta[] | undefined, ref: ProbeResult | null, foreign: ProbeResult | null): TrackMeta[] {
  const refIdx = new Set(audioStreams(ref).map((stream) => stream.index));
  const foreignIdx = new Set(audioStreams(foreign).map((stream) => stream.index));
  return (list ?? []).filter((item) => (item.role === "ref" ? refIdx.has(item.index) : foreignIdx.has(item.index)));
}

export function effectiveLanguage(stream: Stream, meta: TrackMeta | undefined): string {
  if (meta && "language" in meta && meta.language !== undefined) return normalizeLanguageCode(meta.language);
  return languageCode(stream);
}

export function effectiveTitle(stream: Stream, meta: TrackMeta | undefined): string {
  if (meta && "title" in meta && meta.title !== undefined) return meta.title;
  return stream.title?.trim() ?? "";
}

export function trackTitle(stream: Stream, unnamed: string): string {
  const title = stream.title?.trim();
  return title || unnamed;
}

export function defaultTrackSelection(ref: ProbeOk | null, foreign: ProbeOk | null): {
  diagnosticTracks: SelectedTrack[];
  outputTracks: SelectedTrack[];
} {
  const refAudio = audioStreams(ref);
  const foreignAudio = audioStreams(foreign);
  const diagnosticTracks: SelectedTrack[] = [];
  const outputTracks: SelectedTrack[] = [];
  if (refAudio[0]) {
    diagnosticTracks.push({ role: "ref", index: refAudio[0].index });
    for (const stream of refAudio) outputTracks.push({ role: "ref", index: stream.index });
  }
  if (foreignAudio[0]) {
    diagnosticTracks.push({ role: "foreign", index: foreignAudio[0].index });
    outputTracks.push({ role: "foreign", index: foreignAudio[0].index });
  }
  return { diagnosticTracks, outputTracks };
}

export function pruneTrackList(list: SelectedTrack[] | undefined, ref: ProbeResult | null, foreign: ProbeResult | null): SelectedTrack[] {
  const refIdx = new Set(audioStreams(ref).map((stream) => stream.index));
  const foreignIdx = new Set(audioStreams(foreign).map((stream) => stream.index));
  return (list ?? []).filter((item) => (item.role === "ref" ? refIdx.has(item.index) : foreignIdx.has(item.index)));
}

export function reconcileTrackSelection(
  config: JobConfig,
  ref: ProbeResult | null,
  foreign: ProbeResult | null,
): Partial<JobConfig> {
  let diagnosticTracks = pruneTrackList(config.diagnosticTracks, ref, foreign);
  let outputTracks = pruneTrackList(config.outputTracks, ref, foreign);
  const defaults = defaultTrackSelection(ref?.ok ? ref : null, foreign?.ok ? foreign : null);
  const fill = (role: TrackRole) => {
    if (!diagnosticTracks.some((item) => item.role === role)) {
      diagnosticTracks = [...diagnosticTracks, ...defaults.diagnosticTracks.filter((item) => item.role === role)];
    }
    if (!outputTracks.some((item) => item.role === role)) {
      outputTracks = [...outputTracks, ...defaults.outputTracks.filter((item) => item.role === role)];
    }
  };
  if (!config.skipDiagnostic) fill("ref");
  if (!config.skipDiagnostic) fill("foreign");
  else {
    if (!outputTracks.some((item) => item.role === "ref")) {
      outputTracks = [...outputTracks, ...defaults.outputTracks.filter((item) => item.role === "ref")];
    }
    if (!outputTracks.some((item) => item.role === "foreign")) {
      outputTracks = [...outputTracks, ...defaults.outputTracks.filter((item) => item.role === "foreign")];
    }
  }
  return { diagnosticTracks, outputTracks, trackMeta: pruneTrackMeta(config.trackMeta, ref, foreign) };
}

export type TrackIssue = {
  code: string;
  message: string;
  role?: TrackRole;
  index?: number;
};

export function outputExtension(path: string): string {
  const slash = Math.max(path.lastIndexOf("\\"), path.lastIndexOf("/"));
  const name = slash >= 0 ? path.slice(slash + 1) : path;
  const dot = name.lastIndexOf(".");
  return dot > 0 ? name.slice(dot).toLowerCase() : "";
}

export function copiedCodecFits(codec: string, outputPath: string): boolean {
  const ext = outputExtension(outputPath);
  const name = codec.toLowerCase();
  if (!ext || ext === ".mkv" || ext === ".mka" || ext === ".mks") return true;
  if (ext === ".mp4" || ext === ".m4v" || ext === ".m4a") {
    return ["aac", "ac3", "eac3", "mp3", "alac", "mp4a"].includes(name);
  }
  return true;
}

export function validateTrackSelection(
  config: JobConfig,
  ref: ProbeResult | null,
  foreign: ProbeResult | null,
  copy: {
    needOutput: string;
    needDiagnostic: string;
    missingStream: (role: string, index: number) => string;
    incompatibleCodec: (role: string, index: number, codec: string) => string;
    roleRef: string;
    roleForeign: string;
  },
): TrackIssue[] {
  const issues: TrackIssue[] = [];
  const refAudio = audioStreams(ref);
  const foreignAudio = audioStreams(foreign);
  const lookup = (role: TrackRole, index: number) =>
    (role === "ref" ? refAudio : foreignAudio).find((stream) => stream.index === index);

  const output = pruneTrackList(config.outputTracks, ref, foreign);
  const diagnostic = pruneTrackList(config.diagnosticTracks, ref, foreign);
  if (output.length === 0) issues.push({ code: "no_output_audio", message: copy.needOutput });
  if (diagnostic.length === 0 && !config.skipDiagnostic) {
    issues.push({ code: "no_diagnostic", message: copy.needDiagnostic });
  }

  const seen = new Set<string>();
  for (const pick of output) {
    const key = `${pick.role}:${pick.index}`;
    if (seen.has(key)) continue;
    seen.add(key);
    const stream = lookup(pick.role, pick.index);
    const roleLabel = pick.role === "ref" ? copy.roleRef : copy.roleForeign;
    if (!stream) {
      issues.push({
        code: "missing_stream",
        message: copy.missingStream(roleLabel, pick.index),
        role: pick.role,
        index: pick.index,
      });
      continue;
    }
    if (pick.role === "ref" && !copiedCodecFits(stream.codec, config.output)) {
      issues.push({
        code: "incompatible_codec",
        message: copy.incompatibleCodec(roleLabel, pick.index, stream.codec),
        role: pick.role,
        index: pick.index,
      });
    }
  }
  for (const pick of diagnostic) {
    if (lookup(pick.role, pick.index)) continue;
    const roleLabel = pick.role === "ref" ? copy.roleRef : copy.roleForeign;
    issues.push({
      code: "missing_stream",
      message: copy.missingStream(roleLabel, pick.index),
      role: pick.role,
      index: pick.index,
    });
  }
  return issues;
}

export function deriveLegacyFields(
  config: JobConfig,
  ref: ProbeResult | null,
  foreign: ProbeResult | null,
): Partial<JobConfig> {
  const output = pruneTrackList(config.outputTracks, ref, foreign);
  const diagnostic = pruneTrackList(config.diagnosticTracks, ref, foreign);
  const foreignOut = output.filter((item) => item.role === "foreign");
  const refOut = output.filter((item) => item.role === "ref");
  const refDiag = diagnostic.find((item) => item.role === "ref");
  const foreignIdx = foreignOut.map((item) => item.index);
  const refStream = audioStreams(ref).find((stream) => stream.index === (refDiag ?? refOut[0])?.index);
  const foreignStream = audioStreams(foreign).find((stream) => stream.index === foreignOut[0]?.index);
  const refMeta = (config.trackMeta ?? []).find((item) => item.role === "ref" && item.index === (refDiag ?? refOut[0])?.index);
  const foreignMeta = (config.trackMeta ?? []).find((item) => item.role === "foreign" && item.index === foreignOut[0]?.index);
  const refLang = (refStream ? effectiveLanguage(refStream, refMeta) : "") || config.refLang;
  const foreignLang = (foreignStream ? effectiveLanguage(foreignStream, foreignMeta) : "") || config.foreignLang;
  return {
    foreignTracks: foreignIdx.length ? foreignIdx.join(",") : config.foreignTracks,
    refStreamIdx: refDiag ? String(refDiag.index) : refOut[0] ? String(refOut[0].index) : config.refStreamIdx,
    foreignStreamIdx: foreignOut[0] ? String(foreignOut[0].index) : config.foreignStreamIdx,
    refLang,
    foreignLang,
  };
}

export function summarizeTracks(
  list: SelectedTrack[] | undefined,
  ref: ProbeResult | null,
  foreign: ProbeResult | null,
  locale: Locale,
  unnamedLang: string,
  unnamedTitle: string,
  meta: TrackMeta[] | undefined = [],
): string {
  const items = (list ?? []).map((pick) => {
    const stream = audioStreams(pick.role === "ref" ? ref : foreign).find((item) => item.index === pick.index);
    const row = (meta ?? []).find((item) => item.role === pick.role && item.index === pick.index);
    const name = stream ? (effectiveTitle(stream, row) || unnamedTitle) : `#${pick.index}`;
    const langCode = stream ? effectiveLanguage(stream, row) : "";
    const lang = langCode ? (isoLanguage(langCode)?.[locale === "en" ? "en" : "pt"] ?? langCode.toUpperCase()) : unnamedLang;
    return `${pick.role === "ref" ? "R" : "E"} ${pick.index} · ${lang} · ${name}`;
  });
  return items.join("; ") || "—";
}
