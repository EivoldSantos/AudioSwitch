import { retryJob } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";

export function History() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  return <section className="panel empty">
    <p>{copy.history.empty}</p>
    <div className="actions">
      <button type="button" onClick={() => app.setScreen("diagnostics")}>{copy.history.diagnose}</button>
      <button type="button" onClick={() => void retryJob("").then(() => app.say({ kind: "unavailable", text: `${copy.history.retry}: ${copy.unavailable}` }))}>{copy.history.retry}</button>
    </div>
  </section>;
}
