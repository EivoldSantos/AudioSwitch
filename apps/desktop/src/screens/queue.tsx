import { useEffect } from "react";
import { cancelJob, pauseJob, resumeJob, retryJob } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName } from "../types";

export function Queue() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");

  function blocked(label: string) {
    app.say({ kind: "unavailable", text: `${label}: ${copy.unavailable}` });
  }

  function openItem(id: string) {
    const item = app.queue.find((row) => row.id === id);
    if (!item) return;
    app.patch(item.config);
    app.setStep("review");
    app.setScreen("diagnostics");
  }

  useEffect(() => {
    function onKey(event: KeyboardEvent) {
      if (!event.altKey || (event.key !== "ArrowUp" && event.key !== "ArrowDown")) return;
      const id = (document.activeElement as HTMLElement | null)?.dataset.queueId;
      if (!id) return;
      event.preventDefault();
      app.moveQueue(id, event.key === "ArrowUp" ? -1 : 1);
    }
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [app]);

  return <div>
    <p className="muted">{copy.queue.hint}</p>
    {app.queue.length === 0 && <section className="panel empty"><p>{copy.queue.empty}</p></section>}
    {app.queue.length > 0 && <>
      <h2>{copy.queue.drafts}</h2>
      <table>
        <thead>
          <tr>
            <th>{copy.common.name}</th>
            <th>{copy.common.status}</th>
            <th>{copy.queue.progress}</th>
            <th>{copy.common.actions}</th>
          </tr>
        </thead>
        <tbody>
          {app.queue.map((item, index) => <tr key={item.id} data-queue-id={item.id} tabIndex={0}>
            <td>{item.name || fileName(item.config.ref)}</td>
            <td>{item.status}</td>
            <td><progress aria-label={copy.queue.progress} /></td>
            <td className="row wrap">
              <button type="button" onClick={() => openItem(item.id)}>{copy.queue.openJob}</button>
              <button type="button" disabled={index === 0} onClick={() => app.moveQueue(item.id, -1)}>{copy.queue.up}</button>
              <button type="button" disabled={index === app.queue.length - 1} onClick={() => app.moveQueue(item.id, 1)}>{copy.queue.down}</button>
              <button type="button" onClick={() => { void pauseJob(item.id); blocked(copy.queue.pause); }}>{copy.queue.pause}</button>
              <button type="button" onClick={() => { void resumeJob(item.id); blocked(copy.queue.resume); }}>{copy.queue.resume}</button>
              <button type="button" onClick={() => { void cancelJob(item.id); blocked(copy.queue.cancel); }}>{copy.queue.cancel}</button>
              <button type="button" onClick={() => { void retryJob(item.id); blocked(copy.queue.retry); }}>{copy.queue.retry}</button>
              <button type="button" onClick={() => app.removeQueue(item.id)}>{copy.common.remove}</button>
            </td>
          </tr>)}
        </tbody>
      </table>
    </>}
  </div>;
}
