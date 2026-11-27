import { useEffect, useState } from "react";
import { hwUsage, isTauri } from "./engine";

export type HwUsageAdapter = {
  key: string;
  name: string;
  role?: string;
  integrated?: boolean;
  util: number;
  decode: number;
  dedicatedUsedMiB: number;
  dedicatedMiB: number;
};

export type HwUsageSample = {
  cpu: number;
  adapters: HwUsageAdapter[];
};

const empty: HwUsageSample = { cpu: 0, adapters: [] };

function asNumber(value: unknown): number {
  return typeof value === "number" && Number.isFinite(value) ? value : 0;
}

export function useHwUsage(enabled: boolean): HwUsageSample {
  const [sample, setSample] = useState<HwUsageSample>(empty);

  useEffect(() => {
    if (!enabled || !isTauri()) {
      setSample(empty);
      return;
    }
    let active = true;
    let timer: number | undefined;
    async function poll() {
      try {
        const response = await hwUsage();
        if (!active || !response.ok) return;
        const adapters: HwUsageAdapter[] = [];
        if (Array.isArray(response.adapters)) {
          for (const item of response.adapters) {
            if (!item || typeof item !== "object") continue;
            const row = item as Record<string, unknown>;
            adapters.push({
              key: typeof row.key === "string" ? row.key : "",
              name: typeof row.name === "string" ? row.name : "",
              role: typeof row.role === "string" ? row.role : undefined,
              integrated: row.integrated === true,
              util: asNumber(row.util),
              decode: asNumber(row.decode),
              dedicatedUsedMiB: asNumber(row.dedicatedUsedMiB),
              dedicatedMiB: asNumber(row.dedicatedMiB),
            });
          }
        }
        const next: HwUsageSample = { cpu: asNumber(response.cpu), adapters };
        setSample((current) => {
          if (current.cpu === next.cpu && current.adapters.length === next.adapters.length &&
              current.adapters.every((adapter, index) => {
                const other = next.adapters[index];
                return adapter.key === other.key && adapter.util === other.util &&
                  adapter.decode === other.decode && adapter.dedicatedUsedMiB === other.dedicatedUsedMiB;
              })) {
            return current;
          }
          return next;
        });
      } catch {
        // Keep the last sample if a usage request fails transiently.
      } finally {
        if (active) timer = window.setTimeout(() => void poll(), 500);
      }
    }
    void poll();
    return () => {
      active = false;
      window.clearTimeout(timer);
    };
  }, [enabled]);

  return enabled ? sample : empty;
}
