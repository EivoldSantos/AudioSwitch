import type { JobConfig, Locale, ProbeOk, ProbeResult, Stream } from "./types";

export type TrackRole = "ref" | "foreign";

export type SelectedTrack = {
  role: TrackRole;
  index: number;
};

const LANGUAGE_PT: Record<string, string> = {
  aar: "Afar", abk: "Abecásio", afr: "Africâner", amh: "Amárico", ara: "Árabe", aze: "Azeri",
  bel: "Bielorrusso", ben: "Bengali", bos: "Bósnio", bul: "Búlgaro", cat: "Catalão", ces: "Tcheco",
  cym: "Galês", dan: "Dinamarquês", deu: "Alemão", ell: "Grego", eng: "Inglês", epo: "Esperanto",
  spa: "Espanhol", est: "Estoniano", eus: "Basco", fas: "Persa", fin: "Finlandês", fra: "Francês",
  gle: "Irlandês", glg: "Galego", heb: "Hebraico", hin: "Hindi", hrv: "Croata", hun: "Húngaro",
  hye: "Armênio", ind: "Indonésio", isl: "Islandês", ita: "Italiano", jpn: "Japonês", kat: "Georgiano",
  khm: "Khmer", kor: "Coreano", lao: "Laosiano", lav: "Letão", lit: "Lituano", mkd: "Macedônio",
  mal: "Malaiala", mar: "Marata", msa: "Malaio", mya: "Birmanês", nld: "Holandês", nor: "Norueguês",
  pan: "Punjabi", pol: "Polonês", por: "Português", ron: "Romeno", rus: "Russo", slk: "Eslovaco",
  slv: "Esloveno", srp: "Sérvio", swe: "Sueco", tam: "Tâmil", tel: "Telugo", tha: "Tailandês",
  tur: "Turco", ukr: "Ucraniano", urd: "Urdu", vie: "Vietnamita", zho: "Chinês", zul: "Zulu",
};

const LANGUAGE_EN: Record<string, string> = {
  aar: "Afar", abk: "Abkhaz", afr: "Afrikaans", amh: "Amharic", ara: "Arabic", aze: "Azerbaijani",
  bel: "Belarusian", ben: "Bengali", bos: "Bosnian", bul: "Bulgarian", cat: "Catalan", ces: "Czech",
  cym: "Welsh", dan: "Danish", deu: "German", ell: "Greek", eng: "English", epo: "Esperanto",
  spa: "Spanish", est: "Estonian", eus: "Basque", fas: "Persian", fin: "Finnish", fra: "French",
  gle: "Irish", glg: "Galician", heb: "Hebrew", hin: "Hindi", hrv: "Croatian", hun: "Hungarian",
  hye: "Armenian", ind: "Indonesian", isl: "Icelandic", ita: "Italian", jpn: "Japanese", kat: "Georgian",
  khm: "Khmer", kor: "Korean", lao: "Lao", lav: "Latvian", lit: "Lithuanian", mkd: "Macedonian",
  mal: "Malayalam", mar: "Marathi", msa: "Malay", mya: "Burmese", nld: "Dutch", nor: "Norwegian",
  pan: "Punjabi", pol: "Polish", por: "Portuguese", ron: "Romanian", rus: "Russian", slk: "Slovak",
  slv: "Slovenian", srp: "Serbian", swe: "Swedish", tam: "Tamil", tel: "Telugu", tha: "Thai",
  tur: "Turkish", ukr: "Ukrainian", urd: "Urdu", vie: "Vietnamese", zho: "Chinese", zul: "Zulu",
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

const ISO1_TO_ISO2: Record<string, string> = {
  aa: "aar", ab: "abk", af: "afr", am: "amh", ar: "ara", az: "aze", be: "bel", bn: "ben",
  bs: "bos", bg: "bul", ca: "cat", cs: "ces", cy: "cym", da: "dan", de: "deu", el: "ell",
  en: "eng", eo: "epo", es: "spa", et: "est", eu: "eus", fa: "fas", fi: "fin", fr: "fra",
  ga: "gle", gl: "glg", he: "heb", hi: "hin", hr: "hrv", hu: "hun", hy: "hye", id: "ind",
  is: "isl", it: "ita", ja: "jpn", ka: "kat", km: "khm", ko: "kor", lo: "lao", lv: "lav",
  lt: "lit", mk: "mkd", ml: "mal", mr: "mar", ms: "msa", my: "mya", nl: "nld", no: "nor",
  pa: "pan", pl: "pol", pt: "por", ro: "ron", ru: "rus", sk: "slk", sl: "slv", sr: "srp",
  sv: "swe", ta: "tam", te: "tel", th: "tha", tr: "tur", uk: "ukr", ur: "urd", vi: "vie",
  zh: "zho", zu: "zul",
};

export function languageCode(stream: Stream): string {
  let raw = (stream.language ?? "").trim().toLowerCase();
  if (!raw || raw === "und" || raw === "unk" || raw === "unknown") return "";
  const dash = raw.indexOf("-");
  if (dash === 2) raw = raw.slice(0, 2);
  if (raw.length === 2) return ISO1_TO_ISO2[raw] ?? raw;
  return raw.slice(0, 3);
}

export function languageLabel(stream: Stream, locale: Locale, unnamed: string): string {
  const code = languageCode(stream);
  if (!code) return unnamed;
  const map = locale === "en" ? LANGUAGE_EN : LANGUAGE_PT;
  return map[code] ?? code.toUpperCase();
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
  return { diagnosticTracks, outputTracks };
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
  return {
    foreignTracks: foreignIdx.length ? foreignIdx.join(",") : config.foreignTracks,
    refStreamIdx: refDiag ? String(refDiag.index) : refOut[0] ? String(refOut[0].index) : config.refStreamIdx,
    foreignStreamIdx: foreignOut[0] ? String(foreignOut[0].index) : config.foreignStreamIdx,
    refLang: languageCode(refStream ?? { index: -1, type: "audio", codec: "", language: config.refLang, title: null }) || config.refLang,
    foreignLang: languageCode(foreignStream ?? { index: -1, type: "audio", codec: "", language: config.foreignLang, title: null }) || config.foreignLang,
  };
}

export function summarizeTracks(
  list: SelectedTrack[] | undefined,
  ref: ProbeResult | null,
  foreign: ProbeResult | null,
  locale: Locale,
  unnamedLang: string,
  unnamedTitle: string,
): string {
  const items = (list ?? []).map((pick) => {
    const stream = audioStreams(pick.role === "ref" ? ref : foreign).find((item) => item.index === pick.index);
    const name = stream ? trackTitle(stream, unnamedTitle) : `#${pick.index}`;
    const lang = stream ? languageLabel(stream, locale, unnamedLang) : unnamedLang;
    return `${pick.role === "ref" ? "R" : "E"} ${pick.index} · ${lang} · ${name}`;
  });
  return items.join("; ") || "—";
}
