import { describe, expect, it } from "vitest";
import { previewToRef, refToPreview, referenceSpan, type PreviewClip } from "./preview-map";

const clips: PreviewClip[] = [
  { start: 12, duration: 10 },
  { start: 40, duration: 10 },
  { start: 90, duration: 10 },
];

describe("preview map", () => {
  it("converts preview time into the source timeline", () => {
    expect(previewToRef(0, clips)).toBe(12);
    expect(previewToRef(10, clips)).toBe(22);
    expect(previewToRef(15, clips)).toBe(45);
    expect(previewToRef(30, clips)).toBe(100);
  });

  it("converts a source time into the concatenated preview", () => {
    expect(refToPreview(12, clips)).toBe(0);
    expect(refToPreview(45, clips)).toBe(15);
    expect(refToPreview(95, clips)).toBe(25);
  });

  it("reports the last covered reference instant", () => {
    expect(referenceSpan(clips)).toBe(100);
  });
});
