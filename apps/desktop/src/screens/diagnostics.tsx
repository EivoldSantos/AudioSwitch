import { useEffect, useMemo, useRef, useState } from "react";
import { approveReview, cancelJob, generatePreview, jobStatus, listPreviewTracks, peekPreview, previewProgress, previewUrl, recalculateReview } from "../engine";
import { logEvent } from "../log";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName, formatTimecode, stageProgress, type Anchor, type Envelope, type JobStatus, type Segment } from "../types";
import { previewToRef, refToPreview, referenceSpan, type PreviewClip } from "../preview-map";
import { languageLabel, trackTitle } from "../track-selection";
import { Field } from "../widgets";

type PreviewOk = Envelope & { output?: string; duration?: number; audioLanguage?: string; audioCodec?: string };
type StatusOk = Envelope & { checkpoint?: { anchors?: Anchor[]; segments?: Segment[] }; status?: string };
type PreviewTrack = {
  id: string;
  role: "ref" | "foreign" | "output";
  path: string;
  streamIndex: number;
  language?: string | null;
  codec?: string;
  title?: string | null;
};

function asAnchors(value: unknown): Anchor[] {
  return Array.isArray(value) ? value.filter((item): item is Anchor => item && typeof item === "object" && typeof (item as Anchor).ref === "number") : [];
}

function asSegments(value: unknown): Segment[] {
  return Array.isArray(value) ? value.filter((item): item is Segment => item && typeof item === "object" && typeof (item as Segment).refStart === "number") : [];
}

export function Diagnostics() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const videoRef = useRef<HTMLVideoElement>(null);
  const generatingRef = useRef(false);
  const [filter, setFilter] = useState<"all" | "warnings" | "errors">("all");
  const [playhead, setPlayhead] = useState(0);
  const [duration, setDuration] = useState(0);
  const [src, setSrc] = useState("");
  const [anchors, setAnchors] = useState<Anchor[]>([]);
  const [segments, setSegments] = useState<Segment[]>([]);
  const [undo, setUndo] = useState<Anchor[][]>([]);
  const [selected, setSelected] = useState<number | null>(null);
  const [logs, setLogs] = useState<{ kind: "info" | "warning" | "error"; text: string }[]>([]);
  const [jobStatusLabel, setJobStatusLabel] = useState("");
  const [tracks, setTracks] = useState<PreviewTrack[]>([]);
  const [trackId, setTrackId] = useState("");
  const [previewBusy, setPreviewBusy] = useState(false);
  const [previewPct, setPreviewPct] = useState(0);
  const [previewStage, setPreviewStage] = useState("");
  const [clips, setClips] = useState<PreviewClip[]>([]);
  const dirtyRef = useRef(false);

  const jobId = app.activeJobId || app.queue.find((item) => item.native)?.id || "";
  const job = app.queue.find((item) => item.id === jobId);
  const selectedAnchor = selected !== null ? anchors[selected] : undefined;
  const maxTime = referenceSpan(clips) || Math.max(0, ...segments.map((item) => item.refEnd), ...anchors.map((item) => item.ref), duration, 1);
  const queueStatus: Record<JobStatus, string> = {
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
  const liveStatus = (job?.status && queueStatus[job.status]) || (jobStatusLabel && queueStatus[jobStatusLabel as JobStatus]) || jobStatusLabel;
  const jobPct = job ? stageProgress(job.status, job.stage) : null;
  const jobActive = !!job && ["queued", "analyzing", "rendering", "publishing", "cancelling", "paused"].includes(job.status);
  const jobRunning = !!job && ["queued", "analyzing", "rendering", "publishing"].includes(job.status);
  const jobCancelling = job?.status === "cancelling";

  function log(kind: "info" | "warning" | "error", text: string) {
    setLogs((list) => [{ kind, text }, ...list].slice(0, 80));
  }

  async function report(label: string, result: Envelope) {
    if (!result.ok) {
      log("error", `${label}: ${result.error.message}`);
      app.say({ kind: "error", text: `${label}: ${result.error.message}` });
      return false;
    }
    await app.refreshJobs();
    return true;
  }

  async function loadStatus() {
    if (!jobId) return;
    const result = await jobStatus(jobId) as StatusOk;
    if (!result.ok) return;
    setJobStatusLabel(String(result.status ?? ""));
    const nextAnchors = asAnchors(result.checkpoint?.anchors);
    const nextSegments = asSegments(result.checkpoint?.segments);
    if (!dirtyRef.current) setAnchors(nextAnchors);
    setSegments(nextSegments);
  }

  useEffect(() => {
    void loadStatus();
    const timer = window.setInterval(() => { void loadStatus(); }, 1000);
    return () => window.clearInterval(timer);
  }, [jobId]);

  useEffect(() => {
    if (!jobId) {
      setTracks([]);
      setTrackId("");
      return;
    }
    void listPreviewTracks(jobId).then((result) => {
      if (!result.ok) return;
      const next = ((result as Envelope & { tracks?: PreviewTrack[] }).tracks ?? []).filter(
        (item) => item && typeof item.streamIndex === "number",
      );
      setTracks(next);
      setTrackId((current) => current && next.some((item) => item.id === current) ? current : next[0]?.id ?? "");
    });
  }, [jobId, jobStatusLabel]);

  useEffect(() => {
    if (!jobId) {
      setSrc("");
      setPreviewBusy(false);
      return;
    }
    let cancelled = false;
    let timer = 0;
    const track = tracks.find((item) => item.id === trackId);
    const audio = track
      ? { streamIndex: track.streamIndex, trackId: track.id }
      : trackId ? { trackId } : undefined;

    async function tick() {
      const peeked = await peekPreview(jobId, audio);
      if (cancelled) return true;
      if (generatingRef.current) return false;
      if (peeked.ready && peeked.output) {
        setSrc(previewUrl(String(peeked.output)));
        const nextClips = Array.isArray((peeked as { clips?: PreviewClip[] }).clips)
          ? ((peeked as { clips?: PreviewClip[] }).clips ?? [])
          : [];
        if (nextClips.length) setClips(nextClips);
        setPreviewBusy(false);
        setPreviewStage("");
        return true;
      }
      if ((peeked.percent ?? 0) > 0 || peeked.stage) {
        setPreviewBusy(true);
        setPreviewPct(peeked.percent ?? 1);
        setPreviewStage(peeked.stage || "extract");
      }
      return false;
    }

    void tick().then((done) => {
      if (cancelled || done) return;
      timer = window.setInterval(() => {
        void tick().then((ready) => {
          if (ready) window.clearInterval(timer);
        });
      }, 400);
    });

    return () => {
      cancelled = true;
      window.clearInterval(timer);
    };
  }, [jobId, trackId]);

  useEffect(() => {
    function onKey(event: KeyboardEvent) {
      const tag = (event.target as HTMLElement | null)?.tagName;
      if (tag === "INPUT" || tag === "TEXTAREA" || tag === "SELECT") return;
      const video = videoRef.current;
      if (event.code === "Space") {
        if (event.target === video) return;
        event.preventDefault();
        if (!video) return;
        if (video.paused) void video.play();
        else video.pause();
      }
      if (event.key === "ArrowLeft" || event.key === "ArrowRight") {
        event.preventDefault();
        const delta = event.key === "ArrowLeft" ? -2 : 2;
        if (video && Number.isFinite(video.duration)) {
          video.currentTime = Math.min(Math.max(0, video.currentTime + delta), video.duration);
        } else {
          setPlayhead((value) => Math.min(Math.max(0, value + delta), maxTime));
        }
      }
    }
    window.addEventListener("keydown", onKey);
    return () => window.removeEventListener("keydown", onKey);
  }, [maxTime]);

  const visibleLogs = useMemo(() => {
    if (filter === "warnings") return logs.filter((item) => item.kind === "warning");
    if (filter === "errors") return logs.filter((item) => item.kind === "error");
    return logs;
  }, [filter, logs]);

  function seekTo(time: number) {
    const video = videoRef.current;
    setPlayhead(time);
    const previewTime = clips.length ? refToPreview(time, clips) : time;
    if (video && Number.isFinite(video.duration)) video.currentTime = Math.min(previewTime, video.duration);
  }

  function commitAnchors(next: Anchor[]) {
    dirtyRef.current = true;
    setUndo((stack) => [...stack, anchors]);
    setAnchors(next);
  }

  function trackLabel(track: PreviewTrack): string {
    const role = track.role === "foreign" ? copy.diagnostics.foreignAudio
      : track.role === "output" ? copy.diagnostics.outputAudio
      : copy.diagnostics.refAudio;
    const stream = {
      index: track.streamIndex,
      type: "audio",
      codec: track.codec ?? "",
      language: track.language ?? null,
      title: track.title ?? null,
    };
    const lang = languageLabel(stream, app.locale ?? "pt", copy.wizard.unnamedLang);
    const name = trackTitle(stream, copy.wizard.unnamedTitle);
    const extra = [track.codec, name !== copy.wizard.unnamedTitle ? name : ""].filter(Boolean).join(" · ");
    return extra ? `${role} · ${lang} · ${extra}` : `${role} · ${lang}`;
  }

  function stageLabel(stage: string): string {
    if (stage === "encode") return copy.diagnostics.stageEncode;
    if (stage === "mux") return copy.diagnostics.stageMux;
    return copy.diagnostics.stageExtract;
  }

  async function onGenerate(nextTrackId = trackId) {
    if (!jobId || previewBusy) {
      if (!jobId) app.say({ kind: "error", text: copy.diagnostics.emptyAnchors });
      return;
    }
    const track = tracks.find((item) => item.id === nextTrackId);
    const resumeAt = videoRef.current?.currentTime ?? playhead;
    const audio = track ? { path: track.path, streamIndex: track.streamIndex, trackId: track.id } : undefined;
    generatingRef.current = true;
    setPreviewBusy(true);
    setPreviewPct(1);
    setPreviewStage("extract");
    app.setBusy(copy.diagnostics.generating);
    logEvent("INFO", "ui", "preview.start", "Preview generation requested", {
      trackId: nextTrackId,
      streamIndex: track?.streamIndex,
      path: track?.path,
    }, jobId);
    let keepBusy = false;
    const timer = window.setInterval(() => {
      void previewProgress(jobId, audio).then((status) => {
        if (typeof status.percent === "number") setPreviewPct(status.percent);
        if (status.stage) setPreviewStage(status.stage);
      });
    }, 250);
    try {
      const result = await generatePreview(jobId, audio) as PreviewOk & { clips?: PreviewClip[] };
      if (!result.ok && result.error.code === "preview_busy") {
        logEvent("WARNING", "ui", "preview.busy", result.error.message, { trackId: nextTrackId }, jobId);
        keepBusy = true;
        generatingRef.current = false;
        return;
      }
      logEvent(result.ok ? "INFO" : "ERROR", "ui", result.ok ? "preview.done" : "preview.failed",
        result.ok ? "Preview generation finished" : result.error.message,
        { trackId: nextTrackId, errorCode: result.ok ? undefined : result.error.code, output: result.output },
        jobId);
      setPreviewPct(100);
      if (Array.isArray(result.clips) && result.clips.length) setClips(result.clips);
      let output = typeof result.output === "string" ? result.output : "";
      if (!result.ok || !output) {
        const peeked = await peekPreview(jobId, audio);
        if (peeked.ready && peeked.output) output = String(peeked.output);
      }
      if (!output) {
        await report(copy.diagnostics.generate, result);
        return;
      }
      if (!result.ok) await app.refreshJobs();
      setSrc(previewUrl(output));
      setDuration(typeof result.duration === "number" ? result.duration : 0);
      const lang = result.audioLanguage || track?.language || "";
      log("info", `${copy.diagnostics.audioTrack}: ${lang || copy.common.empty} · ${output}`);
      requestAnimationFrame(() => {
        const video = videoRef.current;
        if (!video) return;
        video.muted = false;
        const onReady = () => {
          video.currentTime = Math.min(resumeAt, video.duration || resumeAt);
          video.removeEventListener("loadedmetadata", onReady);
        };
        video.addEventListener("loadedmetadata", onReady);
      });
    } catch (error) {
      logEvent("ERROR", "ui", "preview.exception", error instanceof Error ? error.message : String(error), {
        trackId: nextTrackId,
        stack: error instanceof Error ? error.stack : undefined,
      }, jobId);
      const peeked = await peekPreview(jobId, audio);
      if (peeked.ready && peeked.output) {
        setSrc(previewUrl(String(peeked.output)));
        return;
      }
      app.say({ kind: "error", text: `${copy.diagnostics.generate}: ${error instanceof Error ? error.message : String(error)}` });
    } finally {
      window.clearInterval(timer);
      generatingRef.current = false;
      app.setBusy("");
      if (!keepBusy) {
        setPreviewBusy(false);
        setPreviewStage("");
      }
    }
  }

  async function onRecalculate() {
    if (!jobId) return;
    const result = await recalculateReview(jobId, anchors);
    if (!(await report(copy.diagnostics.recalculate, result))) return;
    const saved = result as StatusOk;
    dirtyRef.current = false;
    setAnchors(asAnchors(saved.checkpoint?.anchors));
    setSegments(asSegments(saved.checkpoint?.segments));
    log("info", copy.diagnostics.recalculate);
  }

  async function onCancelJob() {
    if (!jobId) return;
    const result = await cancelJob(jobId);
    if (!(await report(copy.diagnostics.cancelJob, result))) return;
    log("info", copy.queue.cancelling);
  }

  async function onApprove() {
    if (!jobId) return;
    if (anchors.length) {
      const saved = await recalculateReview(jobId, anchors);
      if (!(await report(copy.diagnostics.recalculate, saved))) return;
    }
    const result = await approveReview(jobId);
    if (await report(copy.diagnostics.approve, result)) {
      log("info", copy.diagnostics.approve);
      app.setScreen("queue");
    }
  }

  const pct = maxTime > 0 ? Math.min(100, (playhead / maxTime) * 100) : 0;

  return <div className="diagnostics">
    <p className="muted">{fileName(app.config.ref) || copy.diagnostics.emptyAnchors}{liveStatus ? ` · ${liveStatus}` : ""}{job?.stage ? ` · ${job.stage}` : ""}{previewBusy ? ` · ${stageLabel(previewStage)} ${Math.round(previewPct)}%` : ""}</p>
    <p className="muted">{copy.diagnostics.keyboard}</p>
    {jobActive && <section className="panel job-progress" aria-live="polite">
      <h2>{copy.diagnostics.jobProgress}</h2>
      <p className="muted">{liveStatus}{job?.stage ? ` · ${job.stage}` : ""}{typeof jobPct === "number" ? ` · ${jobPct}%` : ""}</p>
      {jobPct === null ? <progress aria-label={copy.diagnostics.jobProgress} /> : <progress value={jobPct} max={100} aria-label={copy.diagnostics.jobProgress} />}
      {(jobRunning || jobCancelling) && <div className="actions">
        <button type="button" className="danger" disabled={!jobId || jobCancelling} onClick={() => void onCancelJob()}>
          {jobCancelling ? copy.queue.cancelling : copy.diagnostics.cancelJob}
        </button>
      </div>}
    </section>}
    <div className="actions">
      <button type="button" onClick={() => app.setScreen("queue")}>{copy.diagnostics.back}</button>
      <button type="button" className="danger" disabled={!jobId || jobCancelling || !(jobRunning || job?.status === "paused")} onClick={() => void onCancelJob()}>
        {jobCancelling ? copy.queue.cancelling : copy.diagnostics.cancelJob}
      </button>
      <button type="button" className="primary" disabled={!jobId || jobRunning || jobCancelling} onClick={() => void onApprove()}>{copy.diagnostics.approve}</button>
      <button type="button" disabled={!jobId} onClick={() => void onRecalculate()}>{copy.diagnostics.recalculate}</button>
      <button type="button" disabled={!jobId || previewBusy} onClick={() => void onGenerate()}>{previewBusy ? copy.diagnostics.generating : copy.diagnostics.generate}</button>
      <button type="button" onClick={() => {
        commitAnchors([...anchors, { ref: playhead, foreign: selectedAnchor?.foreign ?? playhead, origin: "manual" }]);
        setSelected(anchors.length);
      }}>{copy.diagnostics.add}</button>
      <button type="button" disabled={selected === null} onClick={() => {
        if (selected === null) return;
        const next = anchors.slice();
        next[selected] = { ...next[selected], origin: "manual" };
        commitAnchors(next);
      }}>{copy.diagnostics.edit}</button>
      <button type="button" disabled={selected === null} onClick={() => {
        if (selected === null) return;
        commitAnchors(anchors.filter((_, index) => index !== selected));
        setSelected(null);
      }}>{copy.diagnostics.delete}</button>
      <button type="button" disabled={!undo.length} onClick={() => {
        const previous = undo[undo.length - 1];
        setUndo((stack) => stack.slice(0, -1));
        setAnchors(previous);
      }}>{copy.diagnostics.undo}</button>
    </div>

    <section className="panel player">
      <h2>{copy.diagnostics.player}</h2>
      <div className={`stage${previewBusy ? " busy" : src ? " ready" : ""}`} role="region" aria-label={copy.diagnostics.player} aria-busy={previewBusy}>
        {previewBusy ? <>
          <p>{stageLabel(previewStage)}</p>
          <progress value={previewPct} max={100} aria-label={copy.diagnostics.generating} />
          <p className="pct">{Math.round(previewPct)}%</p>
        </> : src ? <video
          ref={videoRef}
          src={src}
          controls
          playsInline
          preload="metadata"
          controlsList="nodownload noremoteplayback"
          onTimeUpdate={(event) => {
            const time = event.currentTarget.currentTime;
            setPlayhead(clips.length ? previewToRef(time, clips) : time);
          }}
          onLoadedMetadata={(event) => {
            setDuration(event.currentTarget.duration || duration);
            event.currentTarget.muted = false;
          }}
        /> : <p>{copy.diagnostics.noPreview}</p>}
      </div>
      {tracks.length > 0 && <Field label={copy.diagnostics.audioTrack}>
        <select value={trackId} disabled={previewBusy} onChange={(e) => {
          setTrackId(e.target.value);
          void onGenerate(e.target.value);
        }}>
          {tracks.map((track) => <option key={track.id} value={track.id}>{trackLabel(track)}</option>)}
        </select>
      </Field>}
    </section>

    <section className="panel">
      <h2>{copy.diagnostics.timeline}</h2>
      <div className="timeline" role="img" aria-label={copy.diagnostics.timeline}>
        {segments.map((item) => <span key={item.index} className="seg" style={{ left: `${(item.refStart / maxTime) * 100}%`, width: `${Math.max(0.4, ((item.refEnd - item.refStart) / maxTime) * 100)}%` }} />)}
        {anchors.map((item, index) => <button key={item.refFrame || `${item.origin ?? "a"}-${item.ref}-${item.foreign}`} type="button" className="anchor-mark" style={{ left: `${(item.ref / maxTime) * 100}%` }} aria-label={formatTimecode(item.ref)} onClick={() => { setSelected(index); seekTo(item.ref); }} />)}
        <span className="playhead" style={{ left: `${pct}%` }} />
      </div>
      <h3>{copy.diagnostics.tabular}</h3>
      <table>
        <thead><tr><th>{copy.diagnostics.refTime}</th><th>{copy.wizard.type}</th><th>{copy.common.name}</th></tr></thead>
        <tbody>
          {segments.length === 0 && <tr><td colSpan={3}>{copy.diagnostics.noMap}</td></tr>}
          {segments.map((item) => <tr key={item.index} tabIndex={0} onClick={() => seekTo(item.refStart)} onKeyDown={(event) => { if (event.key === "Enter") seekTo(item.refStart); }}>
            <td>{formatTimecode(item.refStart)} – {formatTimecode(item.refEnd)}</td>
            <td>segment</td>
            <td>{item.speedFactor?.toFixed(3) ?? copy.common.empty}</td>
          </tr>)}
        </tbody>
      </table>
    </section>

    <div className="grid-2">
      <section className="panel">
        <h2>{copy.diagnostics.anchors}</h2>
        <table>
          <thead><tr><th>{copy.diagnostics.origin}</th><th>{copy.diagnostics.refTime}</th><th>{copy.diagnostics.foreignTime}</th><th>{copy.diagnostics.score}</th><th>{copy.diagnostics.state}</th></tr></thead>
          <tbody>
            {anchors.length === 0 && <tr><td colSpan={5}>{copy.diagnostics.emptyAnchors}</td></tr>}
            {anchors.map((item, index) => <tr key={item.refFrame || `${item.origin ?? "a"}-${item.ref}-${item.foreign}`} className={selected === index ? "selected" : undefined} tabIndex={0} onClick={() => { setSelected(index); seekTo(item.ref); }}>
              <td>{item.origin ?? "visual"}</td>
              <td><input type="number" step="0.01" value={item.ref} onChange={(e) => {
                const next = anchors.slice();
                next[index] = { ...item, ref: Number(e.target.value), origin: "manual" };
                commitAnchors(next);
              }} /></td>
              <td><input type="number" step="0.01" value={item.foreign} onChange={(e) => {
                const next = anchors.slice();
                next[index] = { ...item, foreign: Number(e.target.value), origin: "manual" };
                commitAnchors(next);
              }} /></td>
              <td>{item.score?.toFixed?.(3) ?? copy.common.empty}</td>
              <td>{item.origin === "manual" ? copy.diagnostics.edit : copy.diagnostics.state}</td>
            </tr>)}
          </tbody>
        </table>
      </section>
      <section className="panel">
        <h2>{copy.diagnostics.segments}</h2>
        <table>
          <thead><tr><th>#</th><th>{copy.diagnostics.refTime}</th><th>{copy.diagnostics.foreignTime}</th></tr></thead>
          <tbody>
            {segments.length === 0 && <tr><td colSpan={3}>{copy.diagnostics.emptySegments}</td></tr>}
            {segments.map((item) => <tr key={item.index} tabIndex={0} onClick={() => seekTo(item.refStart)}>
              <td>{item.index}</td>
              <td>{formatTimecode(item.refStart)} – {formatTimecode(item.refEnd)}</td>
              <td>{formatTimecode(item.foreignStart)} – {formatTimecode(item.foreignEnd)}</td>
            </tr>)}
          </tbody>
        </table>
      </section>
    </div>

    <section className="panel">
      <h2>{copy.diagnostics.hardware}</h2>
      <table>
        <thead>
          <tr>
            <th>{copy.diagnostics.hwStream}</th>
            <th>{copy.diagnostics.hwBackend}</th>
            <th>{copy.diagnostics.hwAdapter}</th>
            <th>{copy.diagnostics.hwReason}</th>
          </tr>
        </thead>
        <tbody>
          {(["ref", "foreign"] as const).map((stream) => {
            const row = job?.checkpoint?.hw?.[stream];
            return <tr key={stream}>
              <td>{stream === "ref" ? copy.diagnostics.refAudio : copy.diagnostics.foreignAudio}</td>
              <td>{row?.backend || copy.common.empty}</td>
              <td>{row?.adapter || copy.common.empty}</td>
              <td>{row?.reason || copy.common.empty}</td>
            </tr>;
          })}
        </tbody>
      </table>
    </section>

    <section className="panel">
      <h2>{copy.diagnostics.qc}</h2>
      <p>{copy.diagnostics.noImage}</p>
    </section>

    <section className="panel">
      <h2>{copy.diagnostics.logs}</h2>
      <div className="actions" aria-label={copy.diagnostics.filter}>
        <button type="button" aria-pressed={filter === "all"} onClick={() => setFilter("all")}>{copy.diagnostics.all}</button>
        <button type="button" aria-pressed={filter === "warnings"} onClick={() => setFilter("warnings")}>{copy.diagnostics.warnings}</button>
        <button type="button" aria-pressed={filter === "errors"} onClick={() => setFilter("errors")}>{copy.diagnostics.errors}</button>
      </div>
      {visibleLogs.length === 0 && <p className="muted">{copy.diagnostics.emptyLog}</p>}
      {visibleLogs.length > 0 && <ul className="log-list">{visibleLogs.map((item, index) => <li key={`${item.text}-${index}`} className={item.kind}>{item.text}</li>)}</ul>}
    </section>
  </div>;
}
