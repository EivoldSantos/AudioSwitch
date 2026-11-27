import { useState } from "react";
import { clearAllData, clearCache, openLogsDir, pickFolder } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { ConfirmWipeAll, Field } from "../widgets";

export function Settings() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const locale = app.locale ?? "pt";
  const [wipeOpen, setWipeOpen] = useState(false);
  const [busy, setBusy] = useState(false);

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
