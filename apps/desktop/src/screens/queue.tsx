import { Fragment, useEffect, useMemo, useState } from "react";
import { cancelJob, deleteJob, pauseJob, resumeJob, retryJob } from "../engine";
import {
  batchKey,
  batchLabel,
  finishTimes,
  formatEta,
  groupQueueItems,
  jobRemainingSeconds,
  typicalJobSeconds,
} from "../estimate";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName, HISTORY_STATUSES, type JobStatus, type QueueItem } from "../types";
import { useHwUsage } from "../hw-usage";
import { useJobProgress, type ProgressSample } from "../job-progress";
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
const RUNNING_JOB_STATUSES = new Set<JobStatus>(["analyzing", "rendering", "publishing", "cancelling"]);

function elapsedSeconds(sample: ProgressSample | undefined, now: number): number {
  if (!sample?.startedAt) return 0;
  return Math.max(0, (now - sample.startedAt) / 1000);
}

export function Queue() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const locale = app.locale ?? "pt";
  const [menuId, setMenuId] = useState<string | null>(null);
  const [pending, setPending] = useState<QueueItem | null>(null);
  const [openId, setOpenId] = useState<string | null>(null);
  const [now, setNow] = useState(() => Date.now());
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

  useEffect(() => {
    if (native.length === 0) return;
    const timer = window.setInterval(() => setNow(Date.now()), 1000);
    return () => window.clearInterval(timer);
  }, [native.length]);

  const groups = useMemo(
    () => groupQueueItems(native, (item) => batchKey(item.config)),
    [native],
  );

  const etaById = useMemo(() => {
    const impliedByKey = new Map<string, number[]>();
    for (const item of native) {
      const key = batchKey(item.config);
      const sample = live.get(item.id);
      const elapsed = elapsedSeconds(sample, now);
      if (!sample || sample.percent < 5 || elapsed < 15) continue;
      const rem = jobRemainingSeconds({
        status: item.status,
        percent: sample.percent,
        elapsedSeconds: elapsed,
        heuristicSeconds: 0,
      });
      if (rem === null) continue;
      const total = elapsed + rem;
      const bucket = key ?? `job:${item.id}`;
      const list = impliedByKey.get(bucket) ?? [];
      list.push(total);
      impliedByKey.set(bucket, list);
    }
    const own = native.map((item) => {
      const key = batchKey(item.config);
      const sample = live.get(item.id);
      const elapsed = elapsedSeconds(sample, now);
      const typical = typicalJobSeconds(app.queue, item.config.useCache);
      const implied = (impliedByKey.get(key ?? `job:${item.id}`) ?? []).reduce((sum, value, _, all) => sum + value / all.length, 0);
      const heuristic = implied > 0 ? implied : typical;
      return {
        remaining: jobRemainingSeconds({
          status: item.status,
          percent: sample?.percent ?? (item.status === "queued" || item.status === "paused" ? 0 : null),
          elapsedSeconds: elapsed,
          heuristicSeconds: heuristic,
        }) ?? 0,
        running: RUNNING_JOB_STATUSES.has(item.status),
      };
    });
    const finishes = finishTimes(own, app.prefs.concurrency);
    const map = new Map<string, number>();
    native.forEach((item, index) => map.set(item.id, finishes[index] ?? 0));
    return map;
  }, [native, live, now, app.queue, app.prefs.concurrency]);

  const totalEta = native.length === 0 ? 0 : Math.max(0, ...native.map((item) => etaById.get(item.id) ?? 0));

  return <div>
    <p className="muted">{copy.queue.hint}</p>
    {app.queue.length === 0 && <section className="panel empty"><p>{copy.queue.empty}</p></section>}
    {native.length > 0 && <>
      <h2>{copy.queue.drafts}</h2>
      <section className="panel queue-eta" aria-label={copy.queue.etaTotal}>
        <span>{copy.queue.etaTotal}</span>
        <strong>{totalEta > 0 ? formatEta(totalEta, locale) : copy.queue.etaUnknown}</strong>
      </section>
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
            <th className="eta">{copy.queue.eta}</th>
            <th className="kebab-cell"><span className="sr-only">{copy.common.more}</span></th>
          </tr>
        </thead>
        <tbody>
          {groups.map((group) => {
            const key = group.key;
            const allForKey = key
              ? app.queue.filter((item) => item.native && batchKey(item.config) === key)
              : group.items;
            const done = allForKey.filter((item) => item.status === "completed").length;
            const total = Math.max(allForKey.length, group.items.length);
            const groupEta = Math.max(0, ...group.items.map((item) => etaById.get(item.id) ?? 0));
            const showHead = Boolean(key) && (group.items.length > 1 || total > 1);
            return <Fragment key={key ?? group.items[0]?.id}>
              {showHead && <tr className="batch-head">
                <td colSpan={5}>
                  {copy.queue.batchGroup}: {batchLabel(allForKey.length ? allForKey : group.items)}
                  {" · "}
                  {copy.queue.batchProgress(done, total)}
                  {" · "}
                  {groupEta > 0 ? formatEta(groupEta, locale) : copy.queue.etaUnknown}
                </td>
              </tr>}
              {group.items.map((item) => {
                const liveStatus = LIVE_JOB_STATUSES.has(item.status);
                const sample = liveStatus ? live.get(item.id) : undefined;
                const pct = item.status === "paused" ? null : (sample?.percent ?? (liveStatus ? 0 : null));
                const step = item.status !== "cancelling" && sample && copy.queue.steps[sample.step];
                const progressLabel = step || statusLabel[item.status];
                const waiting = item.status === "paused" && item.stage === "matching";
                const activities = sample?.activities ?? [];
                const expanded = openId === item.id;
                const canExpand = LIVE_JOB_STATUSES.has(item.status);
                const eta = etaById.get(item.id);
                const formatPct = (value: number, estimated?: boolean) =>
                  `${estimated ? "~" : ""}${formatPercent.format(Math.floor(value * 10) / 10)}%`;
                const stepPct = sample?.stepPercent ?? 0;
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
                        {item.status !== "paused" && <progress value={pct ?? 0} max={100} aria-label={progressLabel} />}
                        <span className="queue-progress-value">{pct === null ? "" : formatPct(pct, sample?.estimated)}</span>
                        {canExpand && <button
                          type="button"
                          className="queue-expand"
                          aria-expanded={expanded}
                          aria-label={expanded ? copy.queue.hideDetails : copy.queue.details}
                          onClick={() => setOpenId(expanded ? null : item.id)}
                        >{expanded ? "▴" : "▾"}</button>}
                        <span className="muted queue-progress-step">
                          {copy.queue.overall}: {pct === null ? "—" : formatPct(pct, sample?.estimated)}
                          {sample ? ` · ${copy.queue.stepProgress}: ${progressLabel} ${formatPct(stepPct, sample.estimated)}` : ` · ${progressLabel}`}
                        </span>
                      </div>
                    </td>
                    <td className="eta">{eta && eta > 0 ? formatEta(eta, locale) : copy.queue.etaUnknown}</td>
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
                    <td colSpan={5}>
                      <p className="muted queue-details-title">{copy.queue.overall}: {pct === null ? "—" : formatPct(pct, sample?.estimated)} · {copy.queue.stepProgress}: {progressLabel}{sample ? ` ${formatPct(stepPct, sample.estimated)}` : ""}</p>
                      {activities.length > 1 && <p className="muted queue-details-title">{copy.queue.parallel}</p>}
                      {activities.length === 0 && <p className="muted">{progressLabel}</p>}
                      <ul className="queue-live">
                        {activities.map((activity) => (
                          <li key={activity.id}>
                            <span>{copy.queue.steps[activity.step] || activity.step}{activity.estimated ? ` (${copy.queue.estimated})` : ""}</span>
                            <progress value={activity.percent} max={100} />
                            <span className="queue-progress-value" title={activity.estimated ? copy.queue.estimatedHint : undefined}>{formatPct(activity.percent, activity.estimated)}</span>
                            {activity.detail ? <small className="muted">{activity.detail}</small> : null}
                            {activity.estimated && !activity.detail ? <small className="muted">{copy.queue.estimatedHint}</small> : null}
                          </li>
                        ))}
                      </ul>
                    </td>
                  </tr>}
                </Fragment>;
              })}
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
