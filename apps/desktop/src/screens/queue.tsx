import { Fragment, useEffect, useState } from "react";
import { cancelJob, deleteJob, pauseJob, resumeJob, retryJob } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName, HISTORY_STATUSES, type JobStatus, type QueueItem } from "../types";
import { useHwUsage } from "../hw-usage";
import { useJobProgress } from "../job-progress";
import { UsageGauge } from "../usage-gauge";
import { ConfirmJobDelete, Kebab } from "../widgets";

function shortAdapter(name: string) {
  return name
    .replace(/^NVIDIA GeForce\s+/i, "")
    .replace(/^Intel\(R\)\s+/i, "")
    .replace(/\s*Graphics\s+/i, " ")
    .trim() || name;
}

const LIVE_JOB_STATUSES = new Set<JobStatus>(["queued", "analyzing", "rendering", "publishing", "cancelling"]);

export function Queue() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const [menuId, setMenuId] = useState<string | null>(null);
  const [pending, setPending] = useState<QueueItem | null>(null);
  const [openId, setOpenId] = useState<string | null>(null);
  const formatPercent = new Intl.NumberFormat(app.locale === "en" ? "en" : "pt-BR", { maximumFractionDigits: 1 });
  const running = app.queue.some((item) => item.native && LIVE_JOB_STATUSES.has(item.status));
  const live = useJobProgress(running);
  const usage = useHwUsage(running);
  const statusLabel: Record<JobStatus, string> = {
    draft: copy.queue.draft,
    queued: copy.queue.queued,
    analyzing: copy.queue.analyzing,
    rendering: copy.queue.rendering,
    publishing: copy.queue.publishing,
    cancelling: copy.queue.cancelling,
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

  function askDelete(item: QueueItem) {
    setMenuId(null);
    setPending(item);
  }

  async function confirmDelete(deleteOutput: boolean) {
    const item = pending;
    setPending(null);
    if (!item) return;
    if (!item.native) {
      app.removeQueue(item.id);
      return;
    }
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

  const native = app.queue.filter((item) => item.native && !HISTORY_STATUSES.includes(item.status));
  const drafts = app.queue.filter((item) => !item.native);
  const pendingOutput = pending?.output || pending?.config.output || "";
  const pendingRunning = pending ? ["queued", "analyzing", "rendering", "publishing"].includes(pending.status) : false;

  return <div>
    <p className="muted">{copy.queue.hint}</p>
    {app.queue.length === 0 && <section className="panel empty"><p>{copy.queue.empty}</p></section>}
    {native.length > 0 && <>
      <h2>{copy.queue.drafts}</h2>
      {running && <section className="panel queue-usage" aria-label={copy.queue.usage}>
        <UsageGauge label={copy.queue.cpu} value={usage.cpu} />
        {usage.adapters.map((adapter) => {
          const label = shortAdapter(adapter.name || adapter.key || copy.queue.gpu);
          const vram = adapter.dedicatedMiB > 0
            ? `${formatPercent.format(adapter.dedicatedUsedMiB / 1024)}/${formatPercent.format(adapter.dedicatedMiB / 1024)} GB`
            : "";
          const decode = adapter.decode > 0.5 ? `${copy.queue.decode} ${formatPercent.format(adapter.decode)}%` : "";
          const hint = [decode, vram].filter(Boolean).join(" · ");
          return <UsageGauge key={adapter.key || adapter.name} label={label} value={adapter.util} hint={hint || undefined} />;
        })}
      </section>}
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
            const sample = LIVE_JOB_STATUSES.has(item.status) ? live.get(item.id) : undefined;
            const pct = sample?.percent ?? (item.status === "queued" ? 0 : null);
            const step = item.status !== "cancelling" && sample && copy.queue.steps[sample.step];
            const progressLabel = step || statusLabel[item.status];
            const waiting = item.status === "paused" && item.stage === "matching";
            const activities = sample?.activities ?? [];
            const expanded = openId === item.id;
            const canExpand = LIVE_JOB_STATUSES.has(item.status);
            return <Fragment key={item.id}>
            <tr data-queue-id={item.id} tabIndex={0}>
              <td>
                <button type="button" className="name-link" onClick={() => openItem(item.id)}>
                  {item.name || fileName(item.config.ref)}{waiting ? ` · ${copy.queue.waitingReview}` : ""}
                </button>
              </td>
              <td>{sample && item.status === "queued" ? copy.queue.analyzing : statusLabel[item.status]}{item.error ? ` — ${item.error}` : ""}</td>
              <td>
                <div className="queue-progress">
                  {item.status !== "paused" && <progress value={pct ?? undefined} max={100} aria-label={progressLabel} />}
                  <span className="queue-progress-value">{pct === null ? "" : `${formatPercent.format(Math.floor(pct * 10) / 10)}%`}</span>
                  {canExpand && <button
                    type="button"
                    className="queue-expand"
                    aria-expanded={expanded}
                    aria-label={expanded ? copy.queue.hideDetails : copy.queue.details}
                    onClick={() => setOpenId(expanded ? null : item.id)}
                  >{expanded ? "▴" : "▾"}</button>}
                  <span className="muted queue-progress-step">{progressLabel}</span>
                </div>
              </td>
              <td className="kebab-cell">
                <Kebab id={item.id} openId={menuId} setOpenId={setMenuId} label={copy.common.more}>
                  <button type="button" role="menuitem" onClick={() => openItem(item.id)}>{copy.queue.openJob}</button>
                  <button type="button" role="menuitem" disabled={!["queued", "analyzing", "rendering", "publishing"].includes(item.status)} onClick={() => void run(() => pauseJob(item.id), copy.queue.pause)}>{copy.queue.pause}</button>
                  <button type="button" role="menuitem" disabled={!["paused", "interrupted", "failed", "cancelled"].includes(item.status)} onClick={() => void run(() => resumeJob(item.id), copy.queue.resume)}>{copy.queue.resume}</button>
                  <button type="button" role="menuitem" disabled={["completed", "cancelled", "skipped", "cancelling"].includes(item.status)} onClick={() => void run(() => cancelJob(item.id), copy.queue.cancel)}>{item.status === "cancelling" ? copy.queue.cancelling : copy.queue.cancel}</button>
                  <button type="button" role="menuitem" disabled={!["failed", "interrupted", "cancelled"].includes(item.status)} onClick={() => void run(() => retryJob(item.id), copy.queue.retry)}>{copy.queue.retry}</button>
                  <button type="button" role="menuitem" onClick={() => askDelete(item)}>{copy.queue.deleteJob}</button>
                </Kebab>
              </td>
            </tr>
            {expanded && <tr className="queue-details-row">
              <td colSpan={4}>
                <p className="muted queue-details-title">{copy.queue.parallel}</p>
                {activities.length === 0 && <p className="muted">{progressLabel}</p>}
                <ul className="queue-live">
                  {activities.map((activity) => (
                    <li key={activity.id}>
                      <span>{copy.queue.steps[activity.step] || activity.step}</span>
                      <progress value={activity.percent} max={100} />
                      <span className="queue-progress-value">{formatPercent.format(Math.floor(activity.percent * 10) / 10)}%</span>
                      {activity.detail ? <small className="muted">{activity.detail}</small> : null}
                    </li>
                  ))}
                </ul>
              </td>
            </tr>}
            </Fragment>;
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
                <button type="button" role="menuitem" onClick={() => askDelete(item)}>{copy.queue.deleteJob}</button>
              </Kebab>
            </td>
          </tr>)}
        </tbody>
      </table>
    </>}
    {pending && <ConfirmJobDelete
      name={pending.name || fileName(pending.config.ref || pending.config.output)}
      output={pending.native ? pendingOutput : undefined}
      running={pendingRunning}
      copy={copy}
      onCancel={() => setPending(null)}
      onConfirm={(deleteOutput) => void confirmDelete(deleteOutput)}
    />}
  </div>;
}
