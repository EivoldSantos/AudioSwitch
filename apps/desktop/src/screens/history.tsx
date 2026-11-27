import { useEffect, useState } from "react";
import { deleteJob, retryJob } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName, type HistoryItem } from "../types";
import { ConfirmJobDelete, Kebab } from "../widgets";

export function History() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const [menuId, setMenuId] = useState<string | null>(null);
  const [pending, setPending] = useState<HistoryItem | null>(null);

  function open(id: string) {
    const item = app.history.find((row) => row.id === id);
    if (item?.config) app.patch(item.config);
    app.setActiveJobId(id);
    app.setScreen("diagnostics");
  }

  async function retry(id: string) {
    setMenuId(null);
    const result = await retryJob(id);
    if (!result.ok) app.say({ kind: "error", text: `${copy.history.retry}: ${result.error.message}` });
    else app.setScreen("queue");
    await app.refreshJobs();
  }

  async function confirmDelete(deleteOutput: boolean) {
    const item = pending;
    setPending(null);
    if (!item) return;
    const result = await deleteJob(item.id, deleteOutput);
    if (!result.ok) {
      app.say({ kind: "error", text: `${copy.queue.deleteJob}: ${result.error.message}` });
    } else {
      if (app.activeJobId === item.id) app.setActiveJobId("");
      app.say({ kind: "info", text: copy.queue.deleted });
    }
    await app.refreshJobs();
  }

  useEffect(() => {
    function onKey(event: KeyboardEvent) {
      if (event.key === "Escape") {
        setMenuId(null);
        setPending(null);
      }
    }
    function onDoc(event: MouseEvent) {
      const target = event.target as HTMLElement | null;
      if (target?.closest("[data-kebab]")) return;
      setMenuId(null);
    }
    window.addEventListener("keydown", onKey);
    document.addEventListener("mousedown", onDoc);
    return () => {
      window.removeEventListener("keydown", onKey);
      document.removeEventListener("mousedown", onDoc);
    };
  }, []);

  if (app.history.length === 0) {
    return <section className="panel empty">
      <p>{copy.history.empty}</p>
    </section>;
  }

  return <>
    <table className="queue-table">
      <thead>
        <tr>
          <th>{copy.common.name}</th>
          <th>{copy.history.result}</th>
          <th>{copy.history.artifacts}</th>
          <th className="kebab-cell"><span className="sr-only">{copy.common.more}</span></th>
        </tr>
      </thead>
      <tbody>
        {app.history.map((item) => <tr key={item.id}>
          <td>{item.name || fileName(item.config?.ref ?? "")}</td>
          <td>{item.result}</td>
          <td className="path">{item.note}</td>
          <td className="kebab-cell">
            <Kebab id={item.id} openId={menuId} setOpenId={setMenuId} label={copy.common.more}>
              <button type="button" role="menuitem" onClick={() => open(item.id)}>{copy.history.diagnose}</button>
              <button type="button" role="menuitem" onClick={() => void retry(item.id)}>{copy.history.retry}</button>
              <button type="button" role="menuitem" onClick={() => { setMenuId(null); setPending(item); }}>{copy.queue.deleteJob}</button>
            </Kebab>
          </td>
        </tr>)}
      </tbody>
    </table>
    {pending && <ConfirmJobDelete
      name={pending.name || fileName(pending.config?.ref ?? pending.config?.output ?? "")}
      output={pending.config?.output}
      copy={copy}
      onCancel={() => setPending(null)}
      onConfirm={(deleteOutput) => void confirmDelete(deleteOutput)}
    />}
  </>;
}
