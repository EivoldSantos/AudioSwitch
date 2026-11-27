import { retryJob } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName } from "../types";

export function History() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");

  function open(id: string) {
    const item = app.history.find((row) => row.id === id);
    if (item?.config) app.patch(item.config);
    app.setActiveJobId(id);
    app.setScreen("diagnostics");
  }

  async function retry(id: string) {
    const result = await retryJob(id);
    if (!result.ok) app.say({ kind: "error", text: `${copy.history.retry}: ${result.error.message}` });
    else app.setScreen("queue");
    await app.refreshJobs();
  }

  if (app.history.length === 0) {
    return <section className="panel empty">
      <p>{copy.history.empty}</p>
    </section>;
  }

  return <table>
    <thead>
      <tr>
        <th>{copy.common.name}</th>
        <th>{copy.history.result}</th>
        <th>{copy.history.artifacts}</th>
        <th>{copy.common.actions}</th>
      </tr>
    </thead>
    <tbody>
      {app.history.map((item) => <tr key={item.id}>
        <td>{item.name || fileName(item.config?.ref ?? "")}</td>
        <td>{item.result}</td>
        <td className="path">{item.note}</td>
        <td className="row wrap">
          <button type="button" onClick={() => open(item.id)}>{copy.history.diagnose}</button>
          <button type="button" onClick={() => void retry(item.id)}>{copy.history.retry}</button>
        </td>
      </tr>)}
    </tbody>
  </table>;
}
