import { useEffect, useState } from "react";
import { isTauri, listJobProgress } from "./engine";

export type ProgressActivity = {
  id: string;
  step: string;
  percent: number;
  detail?: string;
  estimated?: boolean;
};

export type ProgressSample = {
  step: string;
  percent: number;
  stepPercent: number;
  estimated: boolean;
  activities: ProgressActivity[];
  startedAt: number | null;
};

const empty = new Map<string, ProgressSample>();

function asNumber(value: unknown): number {
  return typeof value === "number" && Number.isFinite(value) ? value : 0;
}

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
            const row = value as Partial<ProgressSample> & { activities?: unknown };
            if (typeof row.step !== "string" || typeof row.percent !== "number" || !Number.isFinite(row.percent)) continue;
            const activities: ProgressActivity[] = [];
            if (Array.isArray(row.activities)) {
              for (const item of row.activities) {
                if (!item || typeof item !== "object") continue;
                const activity = item as Record<string, unknown>;
                if (typeof activity.step !== "string") continue;
                activities.push({
                  id: typeof activity.id === "string" ? activity.id : activity.step,
                  step: activity.step,
                  percent: asNumber(activity.percent),
                  detail: typeof activity.detail === "string" ? activity.detail : undefined,
                  estimated: activity.estimated === true,
                });
              }
            }
            next.set(id, {
              step: row.step,
              percent: row.percent,
              stepPercent: asNumber(row.stepPercent),
              estimated: row.estimated === true,
              activities,
              startedAt: null,
            });
          }
          setSamples((current) => {
            const stamped = new Map<string, ProgressSample>();
            for (const [id, sample] of next) {
              const previous = current.get(id);
              const startedAt = previous?.startedAt ?? Date.now();
              stamped.set(id, { ...sample, startedAt });
            }
            if (current.size === stamped.size && [...stamped].every(([id, sample]) => {
              const previous = current.get(id);
              if (!previous || previous.step !== sample.step || previous.percent !== sample.percent ||
                  previous.stepPercent !== sample.stepPercent || previous.estimated !== sample.estimated ||
                  previous.startedAt !== sample.startedAt) return false;
              if (previous.activities.length !== sample.activities.length) return false;
              return previous.activities.every((activity, index) => {
                const other = sample.activities[index];
                return activity.id === other.id && activity.step === other.step &&
                  activity.percent === other.percent && activity.detail === other.detail &&
                  activity.estimated === other.estimated;
              });
            })) return current;
            return stamped;
          });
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
