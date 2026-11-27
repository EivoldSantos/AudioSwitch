import { useEffect, useState, type ReactNode } from "react";
import { cancelJob, pauseJob, resumeJob, retryJob } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName, stageProgress, type JobStatus } from "../types";

function Kebab({
  id,
  openId,
  setOpenId,
  label,
  children,
}: {
  id: string;
  openId: string | null;
  setOpenId: (id: string | null) => void;
  label: string;
  children: ReactNode;
}) {
  const open = openId === id;
  return <div className="kebab" data-kebab={id}>
    <button
      type="button"
      className="kebab-btn"
      aria-label={label}
      aria-haspopup="menu"
      aria-expanded={open}
      onClick={(event) => {
        event.stopPropagation();
        setOpenId(open ? null : id);
      }}
    >⋯</button>
    {open && <div className="kebab-menu" role="menu">{children}</div>}
  </div>;
}

export function Queue() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const [menuId, setMenuId] = useState<string | null>(null);
  const statusLabel: Record<JobStatus, string> = {
    draft: copy.queue.draft,
    queued: copy.queue.queued,
    analyzing: copy.queue.analyzing,
    rendering: copy.queue.rendering,
    publishing: copy.queue.publishing,
    paused: copy.queue.paused,
    completed: copy.queue.completed,
    failed: copy.queue.failed,
    cancelled: copy.queue.cancelled,
    skipped: copy.queue.skipped,
    interrupted: copy.queue.interrupted,
  };

  async function run(action: () => Promise<{ ok: boolean; error?: { message: string } }>, label: string) {
    setMenuId(null);
    const result = await action();
    if (!result.ok) app.say({ kind: "error", text: `${label}: ${result.error?.message ?? copy.unavailable}` });
    await app.refreshJobs();
  }

  function openItem(id: string) {
    const item = app.queue.find((row) => row.id === id);
    if (!item) return;
    setMenuId(null);
    app.patch(item.config);
    app.setActiveJobId(id);
    app.setStep("review");
    app.setScreen("diagnostics");
  }

  useEffect(() => {
    function onKey(event: KeyboardEvent) {
      if (event.key === "Escape") setMenuId(null);
      if (!event.altKey || (event.key !== "ArrowUp" && event.key !== "ArrowDown")) return;
      const id = (document.activeElement as HTMLElement | null)?.dataset.queueId;
      if (!id) return;
      event.preventDefault();
      app.moveQueue(id, event.key === "ArrowUp" ? -1 : 1);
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
  }, [app]);

  const native = app.queue.filter((item) => item.native);
  const drafts = app.queue.filter((item) => !item.native);

  return <div>
    <p className="muted">{copy.queue.hint}</p>
    {app.queue.length === 0 && <section className="panel empty"><p>{copy.queue.empty}</p></section>}
    {native.length > 0 && <>
      <h2>{copy.queue.drafts}</h2>
      <table className="queue-table">
        <thead>
          <tr>
            <th>{copy.common.name}</th>
            <th>{copy.common.status}</th>
            <th>{copy.queue.progress}</th>
            <th className="kebab-cell"><span className="sr-only">{copy.common.more}</span></th>
          </tr>
        </thead>
        <tbody>
          {native.map((item) => {
            const pct = stageProgress(item.status, item.stage);
            const waiting = item.status === "paused" && item.stage === "matching";
            return <tr key={item.id} data-queue-id={item.id} tabIndex={0}>
              <td>
                <button type="button" className="name-link" onClick={() => openItem(item.id)}>
                  {item.name || fileName(item.config.ref)}{waiting ? ` · ${copy.queue.waitingReview}` : ""}
                </button>
              </td>
              <td>{statusLabel[item.status]}{item.error ? ` — ${item.error}` : ""}</td>
              <td>{pct === null ? <progress aria-label={copy.queue.progress} /> : <progress value={pct} max={100} aria-label={copy.queue.progress} />}</td>
              <td className="kebab-cell">
                <Kebab id={item.id} openId={menuId} setOpenId={setMenuId} label={copy.common.more}>
                  <button type="button" role="menuitem" onClick={() => openItem(item.id)}>{copy.queue.openJob}</button>
                  <button type="button" role="menuitem" disabled={!["queued", "analyzing", "rendering", "publishing"].includes(item.status)} onClick={() => void run(() => pauseJob(item.id), copy.queue.pause)}>{copy.queue.pause}</button>
                  <button type="button" role="menuitem" disabled={!["paused", "interrupted", "failed", "cancelled"].includes(item.status)} onClick={() => void run(() => resumeJob(item.id), copy.queue.resume)}>{copy.queue.resume}</button>
                  <button type="button" role="menuitem" disabled={["completed", "cancelled", "skipped"].includes(item.status)} onClick={() => void run(() => cancelJob(item.id), copy.queue.cancel)}>{copy.queue.cancel}</button>
                  <button type="button" role="menuitem" disabled={!["failed", "interrupted", "cancelled"].includes(item.status)} onClick={() => void run(() => retryJob(item.id), copy.queue.retry)}>{copy.queue.retry}</button>
                </Kebab>
              </td>
            </tr>;
          })}
        </tbody>
      </table>
    </>}
    {drafts.length > 0 && <>
      <h2>{copy.queue.localDrafts}</h2>
      <table className="queue-table">
        <thead>
          <tr>
            <th>{copy.common.name}</th>
            <th>{copy.common.status}</th>
            <th className="kebab-cell"><span className="sr-only">{copy.common.more}</span></th>
          </tr>
        </thead>
        <tbody>
          {drafts.map((item, index) => <tr key={item.id} data-queue-id={item.id} tabIndex={0}>
            <td>
              <button type="button" className="name-link" onClick={() => openItem(item.id)}>
                {item.name || fileName(item.config.ref)}
              </button>
            </td>
            <td>{copy.queue.draft}</td>
            <td className="kebab-cell">
              <Kebab id={item.id} openId={menuId} setOpenId={setMenuId} label={copy.common.more}>
                <button type="button" role="menuitem" onClick={() => openItem(item.id)}>{copy.queue.openJob}</button>
                <button type="button" role="menuitem" disabled={index === 0} onClick={() => { setMenuId(null); app.moveQueue(item.id, -1); }}>{copy.queue.up}</button>
                <button type="button" role="menuitem" disabled={index === drafts.length - 1} onClick={() => { setMenuId(null); app.moveQueue(item.id, 1); }}>{copy.queue.down}</button>
                <button type="button" role="menuitem" onClick={() => { setMenuId(null); app.removeQueue(item.id); }}>{copy.common.remove}</button>
              </Kebab>
            </td>
          </tr>)}
        </tbody>
      </table>
    </>}
  </div>;
}
