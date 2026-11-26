import { pickFolder } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { Field } from "../widgets";

export function Settings() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const locale = app.locale ?? "pt";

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
      <Field label={copy.settings.cachePath}>
        <div className="row">
          <input className="grow" value={app.prefs.cachePath} onChange={(e) => app.setPrefs({ ...app.prefs, cachePath: e.target.value })} />
          <button type="button" onClick={() => void pickFolder().then((path) => { if (path) app.setPrefs({ ...app.prefs, cachePath: path }); })}>{copy.common.browse}</button>
        </div>
      </Field>
      <button type="button" className="primary" onClick={() => app.say({ kind: "info", text: copy.announce.saved })}>{copy.settings.save}</button>
    </section>
  </div>;
}
