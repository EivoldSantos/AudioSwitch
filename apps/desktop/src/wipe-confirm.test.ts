import { describe, expect, it } from "vitest";
import { wipePhraseMatches } from "./wipe-phrase";

describe("wipe confirmation", () => {
  it("accepts only the exact phrase", () => {
    expect(wipePhraseMatches("delete", "delete")).toBe(true);
    expect(wipePhraseMatches("  delete  ", "delete")).toBe(true);
    expect(wipePhraseMatches("Delete", "delete")).toBe(false);
    expect(wipePhraseMatches("delet", "delete")).toBe(false);
    expect(wipePhraseMatches("", "delete")).toBe(false);
  });
});
