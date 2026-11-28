import { describe, expect, it } from "vitest";
import {
  batchKey,
  extraAudioBytes,
  finishTimes,
  formatBytes,
  formatEta,
  groupQueueItems,
  parseBitrateKbps,
  planFromSizes,
  remainingFromProgress,
  scheduleRemaining,
  workAudioBytes,
} from "./estimate";
import { defaultConfig } from "./types";

describe("estimate", () => {
  it("parses mux bitrate strings", () => {
    expect(parseBitrateKbps("192k")).toBe(192);
    expect(parseBitrateKbps("0.192m")).toBe(192);
    expect(parseBitrateKbps("192")).toBe(192);
  });

  it("adds foreign AAC and optional surround on top of the remux", () => {
    const stereo = extraAudioBytes({
      durationSeconds: 3600,
      foreignTrackCount: 1,
      muxBitrate: "192k",
      upmixEnabled: false,
      upmixKeepStereo: true,
      upmixBitrate: 640,
      upmixForeignCount: 0,
      upmixRefCount: 0,
    });
    expect(stereo).toBeCloseTo(192_000 * 3600 / 8, 0);
    const both = extraAudioBytes({
      durationSeconds: 3600,
      foreignTrackCount: 1,
      muxBitrate: "192k",
      upmixEnabled: true,
      upmixKeepStereo: true,
      upmixBitrate: 640,
      upmixForeignCount: 1,
      upmixRefCount: 0,
    });
    expect(both).toBeCloseTo((192_000 + 640_000) * 3600 / 8, 0);
    const surroundOnly = extraAudioBytes({
      durationSeconds: 3600,
      foreignTrackCount: 1,
      muxBitrate: "192k",
      upmixEnabled: true,
      upmixKeepStereo: false,
      upmixBitrate: 640,
      upmixForeignCount: 1,
      upmixRefCount: 0,
    });
    expect(surroundOnly).toBeCloseTo(640_000 * 3600 / 8, 0);
  });

  it("sizes temporary WAV work from duration", () => {
    expect(workAudioBytes(1, 1)).toBe(48_000 * 2 * 2 * 3);
  });

  it("formats bytes and eta in pt-BR", () => {
    expect(formatBytes(2_891_000_000, "pt")).toMatch(/2,89/);
    expect(formatEta(5 * 3600 + 20 * 60, "pt")).toBe("5 h 20 min");
    expect(formatEta(45, "en")).toBe("45s");
  });

  it("waits for enough progress before projecting remaining time", () => {
    expect(remainingFromProgress(10, 50)).toBeNull();
    expect(remainingFromProgress(20, 50)).toBeCloseTo(20, 5);
  });

  it("schedules remaining work across concurrent slots", () => {
    expect(scheduleRemaining([10, 10, 10], 1)).toBe(30);
    expect(scheduleRemaining([10, 10, 10], 2)).toBe(20);
  });

  it("keeps running jobs on slots before queued work", () => {
    expect(finishTimes(
      [{ remaining: 10, running: true }, { remaining: 20, running: false }, { remaining: 20, running: false }],
      1,
    )).toEqual([10, 30, 50]);
  });

  it("groups batch jobs and keeps singles separate", () => {
    const grouped = groupQueueItems(
      [{ id: "a", batch: "b1" }, { id: "c" }, { id: "d", batch: "b1" }, { id: "e", batch: "b2" }],
      (item) => item.batch ?? null,
    );
    expect(grouped).toEqual([
      { key: "b1", items: [{ id: "a", batch: "b1" }, { id: "d", batch: "b1" }] },
      { key: null, items: [{ id: "c" }] },
      { key: "b2", items: [{ id: "e", batch: "b2" }] },
    ]);
  });

  it("reuses output folders as a fallback batch key", () => {
    expect(batchKey({
      batchId: "",
      outputDir: "D:\\out",
      refDir: "D:\\ref",
      foreignDir: "D:\\for",
      displayId: "S04E01",
    })).toBe("dirs:D:\\out|D:\\ref|D:\\for");
    expect(batchKey({
      outputDir: "D:\\out",
      refDir: "D:\\ref",
      foreignDir: "D:\\for",
      displayId: "filme",
    })).toBeNull();
  });

  it("plans batch output from reference sizes", () => {
    const config = defaultConfig();
    config.outputTracks = [{ role: "foreign", index: 1 }];
    config.muxBitrate = "192k";
    const plan = planFromSizes([1_000_000_000, 1_000_000_000], 3600, config, 1);
    expect(plan.fileCount).toBe(2);
    expect(plan.outputBytes).toBeGreaterThan(2_000_000_000);
    expect(plan.totalSeconds).toBeGreaterThan(plan.jobSeconds);
  });
});
