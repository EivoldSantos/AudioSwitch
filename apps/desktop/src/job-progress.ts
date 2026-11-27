import { useEffect, useState } from "react";
import { isTauri, listJobProgress } from "./engine";

type ProgressSample = { step: string; percent: number };
const empty = new Map<string, ProgressSample>();

export function useJobProgress(enabled: boolean): ReadonlyMap<string, ProgressSample> {
  const [samples, setSamples] = useState<ReadonlyMap<string, ProgressSample>>(empty);

  useEffect(() => {
    if (!enabled || !isTauri()) {
      setSamples(empty);
      return;
    }
    let active = true;
    let timer: number | undefined;
    async function poll() {
      try {
        const response = await listJobProgress();
        if (active && response.ok && response.progress && typeof response.progress === "object") {
          const next = new Map<string, ProgressSample>();
          for (const [id, value] of Object.entries(response.progress)) {
            if (!value || typeof value !== "object") continue;
            const { step, percent } = value as Partial<ProgressSample>;
            if (typeof step === "string" && typeof percent === "number" && Number.isFinite(percent)) {
              next.set(id, { step, percent });
            }
          }
          setSamples((current) => next.size === current.size && [...next].every(([id, sample]) => {
            const previous = current.get(id);
            return previous?.step === sample.step && previous.percent === sample.percent;
          }) ? current : next);
        }
      } catch {
        // Keep the last sample if a progress request fails transiently.
      } finally {
        if (active) timer = window.setTimeout(() => void poll(), 300);
      }
    }
    void poll();
    return () => {
      active = false;
      window.clearTimeout(timer);
    };
  }, [enabled]);

  return enabled ? samples : empty;
}
