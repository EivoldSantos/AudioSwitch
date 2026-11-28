import { describe, expect, it } from "vitest";
import { defaultConfig, type ProbeOk } from "./types";
import {
  defaultTrackSelection,
  hasTrack,
  languageLabel,
  normalizeLanguageCode,
  pruneTrackList,
  reconcileTrackSelection,
  toggleTrack,
  upsertTrackMeta,
  validateTrackSelection,
} from "./track-selection";

const ref: ProbeOk = {
  schemaVersion: 1,
  ok: true,
  durationSeconds: 10,
  format: "mov,mp4",
  chapterCount: 0,
  streams: [
    { index: 0, type: "video", codec: "h264", language: null, title: null },
    { index: 1, type: "audio", codec: "aac", language: "eng", title: "English 5.1" },
  ],
};

const foreign: ProbeOk = {
  schemaVersion: 1,
  ok: true,
  durationSeconds: 10,
  format: "matroska",
  chapterCount: 0,
  streams: [
    { index: 0, type: "video", codec: "mpeg4", language: null, title: null },
    { index: 1, type: "audio", codec: "mp3", language: "por", title: "Português BR" },
    { index: 2, type: "audio", codec: "mp3", language: null, title: null },
  ],
};

const copy = {
  needOutput: "need output",
  needDiagnostic: "need diagnostic",
  missingStream: (role: string, index: number) => `${role} ${index} missing`,
  incompatibleCodec: (role: string, index: number, codec: string) => `${role} ${index} ${codec}`,
  roleRef: "ref",
  roleForeign: "foreign",
};

describe("track selection", () => {
  it("defaults diagnostic and output independently", () => {
    const next = defaultTrackSelection(ref, foreign);
    expect(next.diagnosticTracks).toEqual([
      { role: "ref", index: 1 },
      { role: "foreign", index: 1 },
    ]);
    expect(next.outputTracks).toEqual([
      { role: "ref", index: 1 },
      { role: "foreign", index: 1 },
    ]);
  });

  it("toggles tracks without coupling the two lists", () => {
    const diagnostic = toggleTrack([{ role: "foreign", index: 1 }], "foreign", 2);
    expect(hasTrack(diagnostic, "foreign", 2)).toBe(true);
    expect(hasTrack(toggleTrack(diagnostic, "foreign", 2), "foreign", 2)).toBe(false);
  });

  it("drops picks when the source file no longer has that stream", () => {
    const pruned = pruneTrackList(
      [{ role: "foreign", index: 9 }, { role: "ref", index: 1 }],
      ref,
      foreign,
    );
    expect(pruned).toEqual([{ role: "ref", index: 1 }]);
  });

  it("requires an output track and allows skipping diagnostic", () => {
    const config = {
      ...defaultConfig(),
      output: "out.mkv",
      diagnosticTracks: [],
      outputTracks: [],
      skipDiagnostic: false,
    };
    expect(validateTrackSelection(config, ref, foreign, copy).some((item) => item.code === "no_output_audio")).toBe(true);
    const filled = { ...config, outputTracks: [{ role: "foreign" as const, index: 1 }], skipDiagnostic: true };
    expect(validateTrackSelection(filled, ref, foreign, copy)).toEqual([]);
  });

  it("restores defaults when both lists are empty", () => {
    const next = reconcileTrackSelection(defaultConfig(), ref, foreign);
    expect(next.diagnosticTracks?.length).toBe(2);
    expect(next.outputTracks?.length).toBe(2);
  });

  it("maps ISO language codes to readable names", () => {
    const unnamed = "Sem idioma";
    expect(languageLabel({ index: 1, type: "audio", codec: "aac", language: "pt", title: null }, "pt", unnamed)).toBe("Português");
    expect(languageLabel({ index: 1, type: "audio", codec: "aac", language: "en-US", title: null }, "pt", unnamed)).toBe("Inglês");
    expect(languageLabel({ index: 1, type: "audio", codec: "aac", language: "ger", title: null }, "pt", unnamed)).toBe("Alemão");
    expect(languageLabel({ index: 1, type: "audio", codec: "aac", language: null, title: null }, "pt", unnamed)).toBe(unnamed);
  });

  it("normalizes ISO 639-1, bibliographic and IETF tags to 639-2/T", () => {
    expect(normalizeLanguageCode("pt")).toBe("por");
    expect(normalizeLanguageCode("ger")).toBe("deu");
    expect(normalizeLanguageCode("und")).toBe("");
  });

  it("stores optional language and title overrides per track", () => {
    const next = upsertTrackMeta([], "foreign", 1, { language: "por", title: "Dublagem" });
    expect(next).toEqual([{ role: "foreign", index: 1, language: "por", title: "Dublagem" }]);
    expect(upsertTrackMeta(next, "foreign", 1, { title: "" })).toEqual([
      { role: "foreign", index: 1, language: "por", title: "" },
    ]);
  });
});
