import { useEffect, useState } from "react";
import { clearAllData, clearCache, hwBenchmark, hwInfo, hwRedetect, hwReenable, openLogsDir, pickFolder } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import type { Envelope, GpuMode } from "../types";
import { ConfirmWipeAll, Field } from "../widgets";

type HwAdapter = {
  key?: string;
  name?: string;
  driver?: string;
  vendor?: string;
  role?: string;
  usable?: boolean;
  dedicatedMiB?: number;
  previewEncoder?: string;
  decode?: { codec?: string; bitDepth?: number; profile?: string }[];
};

type HwInfo = Envelope & {
  adapters?: HwAdapter[];
  usableAdapters?: number;
  onBattery?: boolean;
  quarantine?: { adapter?: string; name?: string; codec?: string; reason?: string; at?: string }[];
  crashNotice?: { adapter?: string; codec?: string };
};

export function Settings() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const locale = app.locale ?? "pt";
  const [wipeOpen, setWipeOpen] = useState(false);
  const [busy, setBusy] = useState(false);
  const [hw, setHw] = useState<HwInfo | null>(null);
  const [advanced, setAdvanced] = useState(false);

  useEffect(() => {
    void hwInfo({ gpu: app.prefs.gpu }).then((result) => setHw(result as HwInfo));
  }, [app.prefs.gpu]);

  async function onOpenLogs() {
    const result = await openLogsDir();
    if (!result.ok) app.say({ kind: "error", text: result.error.message || copy.settings.openLogsFailed });
  }

  async function onClearCache() {
    setBusy(true);
    app.setBusy(copy.settings.clearCache);
    try {
      const result = await clearCache(app.prefs.cachePath);
      if (!result.ok) {
        app.say({ kind: "error", text: result.error.message });
        return;
      }
      app.say({ kind: "info", text: copy.settings.clearCacheDone });
    } finally {
      setBusy(false);
      app.setBusy("");
    }
  }

  async function onClearAll() {
    setBusy(true);
    app.setBusy(copy.settings.clearAll);
    try {
      const result = await clearAllData(app.prefs.cachePath);
      if (!result.ok) {
        app.say({ kind: "error", text: result.error.message });
        return;
      }
      setWipeOpen(false);
      await app.refreshJobs();
      app.say({ kind: "info", text: copy.settings.clearAllDone });
    } finally {
      setBusy(false);
      app.setBusy("");
    }
  }

  return <div className="stack">
    <section className="panel">
      <h2>{copy.settings.language}</h2>
      <div className="actions">
        <button type="button" aria-pressed={locale === "pt"} onClick={() => app.setLocale("pt")}>Português</button>
        <button type="button" aria-pressed={locale === "en"} onClick={() => app.setLocale("en")}>English</button>
      </div>
    </section>
    <section className="panel">
      <h2>{copy.settings.mode}</h2>
      <div className="actions">
        <button type="button" aria-pressed={app.mode === "simple"} onClick={() => app.setMode("simple")}>{copy.mode.simple}</button>
        <button type="button" aria-pressed={app.mode === "pro"} onClick={() => app.setMode("pro")}>{copy.mode.pro}</button>
      </div>
    </section>
    <section className="panel">
      <h2>{copy.settings.concurrency}</h2>
      <Field label={copy.settings.concurrency} hint={copy.settings.concurrencyHint}>
        <input type="number" min={1} max={8} value={app.prefs.concurrency} onChange={(e) => app.setPrefs({ ...app.prefs, concurrency: Number(e.target.value) })} />
      </Field>
      <Field label={copy.settings.retention}>
        <input type="number" min={1} value={app.prefs.retentionDays} onChange={(e) => app.setPrefs({ ...app.prefs, retentionDays: Number(e.target.value) })} />
      </Field>
      <Field label={copy.settings.logLevel} hint={copy.settings.logLevelHint}>
        <div className="row">
          <select value={app.prefs.logLevel} onChange={(e) => app.setPrefs({ ...app.prefs, logLevel: e.target.value as typeof app.prefs.logLevel })}>
            <option value="DEBUG">DEBUG</option>
            <option value="INFO">INFO</option>
            <option value="WARNING">WARNING</option>
            <option value="ERROR">ERROR</option>
            <option value="CRITICAL">CRITICAL</option>
          </select>
          <button type="button" disabled={busy} onClick={() => void onOpenLogs()}>{copy.settings.openLogs}</button>
        </div>
      </Field>
      <Field label={copy.settings.cachePath}>
        <div className="row">
          <input className="grow" value={app.prefs.cachePath} onChange={(e) => app.setPrefs({ ...app.prefs, cachePath: e.target.value })} />
          <button type="button" onClick={() => void pickFolder().then((path) => { if (path) app.setPrefs({ ...app.prefs, cachePath: path }); })}>{copy.common.browse}</button>
        </div>
      </Field>
      <button type="button" className="primary" onClick={() => app.say({ kind: "info", text: copy.announce.saved })}>{copy.settings.save}</button>
    </section>
    <section className="panel">
      <h2>{copy.settings.gpu}</h2>
      <p className="muted">{copy.settings.gpuHint}</p>
      {(!hw?.adapters || hw.adapters.length === 0) && <p>{copy.settings.gpuNone}</p>}
      {hw?.crashNotice?.adapter ? <p>{copy.settings.gpuCrash}</p> : null}
      {(hw?.adapters ?? []).map((adapter) => {
        const codecs = (adapter.decode ?? []).map((item) => {
          const bits = item.bitDepth && item.bitDepth > 8 ? ` ${item.bitDepth} bits` : "";
          return `${(item.codec ?? "").toUpperCase()}${bits}`;
        });
        const unique = [...new Set(codecs)].filter(Boolean);
        const status = adapter.usable ? copy.settings.gpuAvailable : copy.settings.gpuUnavailable;
        return <article key={adapter.key || adapter.name} className="panel">
          <h3>{adapter.name || adapter.key}</h3>
          <p className="muted">{adapter.driver} · {adapter.vendor} · {adapter.dedicatedMiB ?? 0} MiB · {status}</p>
          <p>{unique.join(" · ") || copy.common.empty}</p>
          {adapter.previewEncoder ? <p>Preview: {adapter.previewEncoder}</p> : null}
        </article>;
      })}
      <Field label={copy.settings.gpuMode}>
        <select value={app.prefs.gpu.mode} onChange={(e) => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, mode: e.target.value as GpuMode } })}>
          <option value="auto">{copy.settings.gpuAuto}</option>
          <option value="cpu">{copy.settings.gpuCpu}</option>
          <option value="gpu">{copy.settings.gpuGpu}</option>
        </select>
      </Field>
      <div className="field">
        <span>{copy.settings.gpuMemory}</span>
        <div className="actions" role="group" aria-label={copy.settings.gpuMemory}>
          {(["light", "balanced", "max"] as const).map((level) => (
            <button
              key={level}
              type="button"
              aria-pressed={(app.prefs.gpu.memoryBudget ?? "light") === level}
              onClick={() => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, memoryBudget: level } })}
            >
              {level === "light" ? copy.settings.gpuMemoryLight : level === "balanced" ? copy.settings.gpuMemoryBalanced : copy.settings.gpuMemoryMax}
            </button>
          ))}
        </div>
        <small>{copy.settings.gpuMemoryHint}</small>
      </div>
      <button type="button" aria-expanded={advanced} onClick={() => setAdvanced((value) => !value)}>{copy.settings.gpuAdvanced}</button>
      {advanced && <>
        <Field label={copy.settings.gpuAdapter}>
          <select value={app.prefs.gpu.adapter ?? ""} onChange={(e) => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, adapter: e.target.value || null } })}>
            <option value="">{copy.settings.gpuAdapterAuto}</option>
            {(hw?.adapters ?? []).filter((item) => item.usable).map((item) => (
              <option key={item.key} value={item.key}>{item.name}</option>
            ))}
          </select>
        </Field>
        <label className="check">
          <input type="checkbox" checked={app.prefs.gpu.batterySaver} onChange={(e) => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, batterySaver: e.target.checked } })} />
          {copy.settings.gpuBattery}
        </label>
        <Field label={copy.settings.gpuSessions}>
          <input type="number" min={1} max={8} value={app.prefs.gpu.sessionsPerAdapter ?? 2} onChange={(e) => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, sessionsPerAdapter: Number(e.target.value) } })} />
        </Field>
        <label className="check">
          <input type="checkbox" checked={app.prefs.gpu.preview} onChange={(e) => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, preview: e.target.checked } })} />
          {copy.settings.gpuPreview}
        </label>
        <label className="check">
          <input type="checkbox" checked={app.prefs.gpu.fastAnalysis} onChange={(e) => app.setPrefs({ ...app.prefs, gpu: { ...app.prefs.gpu, fastAnalysis: e.target.checked } })} />
          {copy.settings.gpuFast}
        </label>
        <p className="muted">{copy.settings.gpuFastWarn}</p>
        <div className="actions">
          <button type="button" disabled={busy} onClick={() => void hwRedetect().then((result) => setHw(result as HwInfo))}>{copy.settings.gpuRedetect}</button>
          <button type="button" disabled={busy} onClick={() => void hwBenchmark().then((result) => app.say({ kind: "info", text: JSON.stringify((result as Envelope & { note?: string }).note ?? result) }))}>{copy.settings.gpuBench}</button>
        </div>
        {(hw?.quarantine ?? []).length > 0 && <>
          <h3>{copy.settings.gpuQuarantine}</h3>
          <ul>
            {(hw?.quarantine ?? []).map((item, index) => (
              <li key={`${item.adapter}-${item.codec}-${index}`}>
                {item.name || item.adapter} · {item.codec} · {item.reason}
                <button type="button" onClick={() => void hwReenable(item).then((result) => setHw(result as HwInfo))}>{copy.settings.gpuReenable}</button>
              </li>
            ))}
          </ul>
        </>}
      </>}
    </section>
    <section className="panel">
      <h2>{copy.settings.data}</h2>
      <p className="muted">{copy.settings.dataHint}</p>
      <div className="actions">
        <button type="button" disabled={busy} onClick={() => void onClearCache()}>{copy.settings.clearCache}</button>
        <button type="button" className="danger" disabled={busy} onClick={() => setWipeOpen(true)}>{copy.settings.clearAll}</button>
      </div>
    </section>
    {wipeOpen ? <ConfirmWipeAll
      copy={copy}
      busy={busy}
      onCancel={() => { if (!busy) setWipeOpen(false); }}
      onConfirm={() => void onClearAll()}
    /> : null}
  </div>;
}
