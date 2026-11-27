import { afterEach, describe, expect, it, vi } from "vitest";

afterEach(() => {
  vi.resetModules();
  vi.unstubAllGlobals();
});

describe("storage", () => {
  it("falls back to memory when localStorage throws SecurityError", async () => {
    const boom = () => {
      throw new DOMException("blocked", "SecurityError");
    };
    vi.stubGlobal("localStorage", {
      getItem: boom,
      setItem: boom,
      removeItem: boom,
    });
    const storage = await import("./storage");
    expect(storage.loadLocale()).toBe(null);
    storage.saveLocale("pt");
    expect(storage.loadLocale()).toBe("pt");
    expect(storage.isStorageMemoryOnly()).toBe(true);
    storage.saveMode("pro");
    expect(storage.loadMode()).toBe("pro");
  });

  it("keeps existing keys when restore is unused", async () => {
    const store = new Map<string, string>([["audioswitch.locale", "en"]]);
    vi.stubGlobal("localStorage", {
      getItem: (key: string) => store.get(key) ?? null,
      setItem: (key: string, value: string) => {
        store.set(key, value);
      },
      removeItem: (key: string) => {
        store.delete(key);
      },
    });
    const storage = await import("./storage");
    expect(storage.loadLocale()).toBe("en");
    expect(store.has("audioswitch.locale")).toBe(true);
  });
});
