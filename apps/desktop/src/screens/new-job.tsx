import { useEffect, useRef, useState } from "react";
import { setDropHandler } from "../drops";
import { listMediaFiles, pathStat, pickFile, pickFolder, pickSave, probeMedia, startJob } from "../engine";
import { t } from "../i18n";
import {
  formatBytes,
  formatEta,
  planFromSizes,
  type SizePlan,
} from "../estimate";
import { pairEpisodeFiles, type PairPreview } from "../pairing";
import { useApp } from "../state";
import { hasAdvancedOptions, isSubtitlePath, isVideoPath, joinMedia, suggestOutput, type JobConfig, type WizardStep } from "../types";
import { logEvent } from "../log";
import {
  deriveLegacyFields,
  reconcileTrackSelection,
  summarizeTracks,
  toggleTrack,
  upsertTrackMeta,
  validateTrackSelection,
} from "../track-selection";
import { AudioTrackTable, DropZone, Field, Notice, ProbeMeta, Steps } from "../widgets";

const VIDEO = [{ name: "Video", extensions: ["mkv", "mp4", "avi", "mov", "ts", "webm"] }];
const SUB = [{ name: "Subtitle", extensions: ["srt", "ass", "ssa"] }];

export function NewJob() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const hover = useRef<"ref" | "foreign" | "subtitle" | "output" | null>(null);
  const [batch, setBatch] = useState<PairPreview | null>(null);
  const [collision, setCollision] = useState(false);
  const [submitting, setSubmitting] = useState(false);
  const [skipPrompt, setSkipPrompt] = useState(false);
  const [plan, setPlan] = useState<SizePlan | null>(null);
  const firstError = useRef<HTMLParagraphElement>(null);
  const probeGen = useRef({ ref: 0, foreign: 0 });
  const probes = useRef({ ref: app.probeRef, foreign: app.probeForeign });
  probes.current = { ref: app.probeRef, foreign: app.probeForeign };

  useEffect(() => {
    if (!app.config.output) return;
    void pathStat(app.config.output).then((stat) => setCollision(stat.exists));
  }, [app.config.output]);

  useEffect(() => {
    if (app.config.kind !== "batch" || !app.config.refDir || !app.config.foreignDir) {
      setBatch(null);
      return;
    }
    let alive = true;
    Promise.all([listMediaFiles(app.config.refDir), listMediaFiles(app.config.foreignDir)]).then(([ref, foreign]) => {
      if (alive) setBatch(pairEpisodeFiles(ref, foreign));
    }).catch(() => { if (alive) setBatch(null); });
    return () => { alive = false; };
  }, [app.config.kind, app.config.refDir, app.config.foreignDir]);

  useEffect(() => {
    if (app.step !== "review") {
      setPlan(null);
      return;
    }
    let alive = true;
    const duration = (app.probeRef?.ok && app.probeRef.durationSeconds)
      || (app.probeForeign?.ok && app.probeForeign.durationSeconds)
      || 0;
    const paths = app.config.kind === "batch"
      ? (batch?.pairs ?? []).map((pair) => joinMedia(app.config.refDir, pair.ref))
      : (app.config.ref ? [app.config.ref] : []);
    if (paths.length === 0) {
      setPlan(planFromSizes([], duration, app.config, app.prefs.concurrency));
      return;
    }
    void Promise.all(paths.map((path) => pathStat(path))).then((stats) => {
      if (!alive) return;
      setPlan(planFromSizes(stats.map((stat) => stat.size || 0), duration, app.config, app.prefs.concurrency));
    }).catch(() => {
      if (alive) setPlan(planFromSizes(paths.map(() => 0), duration, app.config, app.prefs.concurrency));
    });
    return () => { alive = false; };
  }, [
    app.step, app.config, app.prefs.concurrency, app.probeRef, app.probeForeign,
    batch, app.config.kind, app.config.ref, app.config.refDir,
  ]);

  async function inspect(role: "ref" | "foreign", path: string) {
    const gen = ++probeGen.current[role];
    app.setBusy(copy.wizard.reading);
    app.clearNotice();
    try {
      const result = await probeMedia(path);
      if (gen !== probeGen.current[role]) return;
      if (role === "ref") {
        app.setProbeRef(result);
        probes.current.ref = result;
      } else {
        app.setProbeForeign(result);
        probes.current.foreign = result;
      }
      if (!result.ok) app.say({ kind: "error", text: result.error.message });
      else {
        app.patch((current) => reconcileTrackSelection(current, probes.current.ref, probes.current.foreign));
      }
    } catch (error) {
      if (gen !== probeGen.current[role]) return;
      app.say({ kind: "error", text: String(error) });
    } finally {
      if (gen === probeGen.current[role]) app.setBusy("");
    }
  }

  async function choose(role: "ref" | "foreign" | "subtitle" | "output") {
    if (role === "output") {
      const path = await pickSave(app.config.output || suggestOutput(app.config.ref), VIDEO);
      if (path) app.patch({ output: path });
      return;
    }
    const path = await pickFile(role === "subtitle" ? SUB : VIDEO);
    if (!path) return;
    if (role === "subtitle") app.patch({ subtitle: path });
    else {
      const extra: Partial<JobConfig> = {
        [role]: path,
        diagnosticTracks: [],
        outputTracks: [], upmixTracks: [],
        skipDiagnostic: false,
        trackMeta: (app.config.trackMeta ?? []).filter((item) => item.role !== role),
      };
      if (role === "ref" && !app.config.output) extra.output = suggestOutput(path);
      if (role === "ref") app.setProbeRef(null);
      else app.setProbeForeign(null);
      app.patch(extra);
    }
  }

  async function chooseDir(role: "refDir" | "foreignDir" | "outputDir") {
    const path = await pickFolder();
    if (path) app.patch({ [role]: path });
  }

  function takePaths(paths: string[]) {
    const videos = paths.filter(isVideoPath);
    const subs = paths.filter(isSubtitlePath);
    if (subs[0] && (hover.current === "subtitle" || !app.config.subtitle)) app.patch({ subtitle: subs[0] });
    const zone = hover.current;
    if (zone === "ref" && videos[0]) {
      app.setProbeRef(null);
      app.patch({ ref: videos[0], output: app.config.output || suggestOutput(videos[0]), diagnosticTracks: [], outputTracks: [], upmixTracks: [], skipDiagnostic: false, trackMeta: (app.config.trackMeta ?? []).filter((item) => item.role !== "ref") });
      return;
    }
    if (zone === "foreign" && videos[0]) {
      app.setProbeForeign(null);
      app.patch({ foreign: videos[0], diagnosticTracks: [], outputTracks: [], upmixTracks: [], skipDiagnostic: false, trackMeta: (app.config.trackMeta ?? []).filter((item) => item.role !== "foreign") });
      return;
    }
    if (videos.length === 1) {
      if (!app.config.ref) app.patch({ ref: videos[0], output: app.config.output || suggestOutput(videos[0]) });
      else if (!app.config.foreign) app.patch({ foreign: videos[0] });
      else app.setAssign(videos);
      return;
    }
    if (videos.length >= 2) app.setAssign(videos);
  }

  useEffect(() => {
    setDropHandler(takePaths);
    return () => setDropHandler(null);
  });

  useEffect(() => {
    if (app.config.kind === "single" && app.config.ref) void inspect("ref", app.config.ref);
  }, [app.config.kind, app.config.ref]);
  useEffect(() => {
    if (app.config.kind === "single" && app.config.foreign) void inspect("foreign", app.config.foreign);
  }, [app.config.kind, app.config.foreign]);
  useEffect(() => {
    if (app.config.kind !== "batch") return;
    const pair = batch?.pairs[0];
    if (!pair || !app.config.refDir || !app.config.foreignDir) return;
    void inspect("ref", joinMedia(app.config.refDir, pair.ref));
    void inspect("foreign", joinMedia(app.config.foreignDir, pair.foreign));
  }, [app.config.kind, app.config.refDir, app.config.foreignDir, batch?.pairs[0]?.id, batch?.pairs[0]?.ref, batch?.pairs[0]?.foreign]);

  useEffect(() => {
    const selected = app.config.upmixTracks.filter(({ role, index }) =>
      app.config.outputTracks.some((track) => track.role === role && track.index === index));
    if (selected.length !== app.config.upmixTracks.length) app.patch({ upmixTracks: selected });
  }, [app.config.outputTracks, app.config.upmixTracks]);

  const fileErrors: string[] = [];
  if (app.config.kind === "single") {
    if (!app.config.ref) fileErrors.push(copy.wizard.missingRef);
    if (!app.config.foreign) fileErrors.push(copy.wizard.missingForeign);
    if (!app.config.output) fileErrors.push(copy.wizard.missingOutput);
  } else {
    if (!app.config.refDir) fileErrors.push(copy.wizard.missingRef);
    if (!app.config.foreignDir) fileErrors.push(copy.wizard.missingForeign);
    if (!app.config.outputDir) fileErrors.push(copy.wizard.missingOutput);
    if (batch?.duplicateRef || batch?.duplicateForeign) fileErrors.push(copy.batch.duplicate);
    if (batch && batch.pairs.length === 0 && !batch.duplicateRef && !batch.duplicateForeign) fileErrors.push(copy.batch.none);
  }
  const errors: string[] = [...fileErrors];
  const trackCopy = {
    needOutput: copy.wizard.needOutput,
    needDiagnostic: copy.wizard.needDiagnostic,
    missingStream: copy.wizard.missingStream,
    incompatibleCodec: copy.wizard.incompatibleCodec,
    roleRef: copy.wizard.roleRef,
    roleForeign: copy.wizard.roleForeign,
  };
  const validationConfig = app.config.kind === "batch"
    ? { ...app.config, output: app.config.output || `${app.config.outputDir || "out"}\\lote.mkv` }
    : app.config;
  const trackIssues = app.step !== "files"
    ? validateTrackSelection(validationConfig, app.probeRef, app.probeForeign, trackCopy)
    : [];
  const blockingIssues = trackIssues.filter((item) => item.code !== "no_diagnostic");
  if (blockingIssues[0]) errors.push(blockingIssues[0].message);
  const needsDiagnosticConfirm = trackIssues.some((item) => item.code === "no_diagnostic");

  function go(step: WizardStep) {
    const order: WizardStep[] = ["files", "tracks", "output", "review"];
    if (order.indexOf(step) > 0 && fileErrors.length) {
      app.say({ kind: "error", text: fileErrors[0] });
      app.setStep("files");
      return;
    }
    app.setStep(step);
  }

  function next() {
    const order: WizardStep[] = ["files", "tracks", "output", "review"];
    const index = order.indexOf(app.step);
    if ((app.step === "files" || app.step === "output") && fileErrors.length) {
      app.say({ kind: "error", text: fileErrors[0] });
      firstError.current?.focus();
      return;
    }
    if (app.step === "tracks" && blockingIssues.length) {
      logEvent("WARNING", "ui", "tracks.invalid", blockingIssues[0].message, {
        issues: blockingIssues,
      });
      app.say({ kind: "error", text: blockingIssues[0].message });
      firstError.current?.focus();
      return;
    }
    if (app.step === "tracks" && needsDiagnosticConfirm) {
      setSkipPrompt(true);
      return;
    }
    if (index < order.length - 1) app.setStep(order[index + 1]);
  }

  async function engineAction(label: string, go: "diagnostics" | "queue", extra?: Partial<JobConfig>) {
    if (errors.length || submitting) {
      if (blockingIssues[0]) {
        logEvent("WARNING", "ui", "tracks.invalid", blockingIssues[0].message, { issues: blockingIssues });
      }
      app.say({ kind: "error", text: errors[0] });
      firstError.current?.focus();
      return;
    }
    if (needsDiagnosticConfirm && go === "diagnostics") {
      setSkipPrompt(true);
      return;
    }
    if (app.config.kind === "single" && collision && !app.config.overwrite) {
      app.say({ kind: "error", text: copy.wizard.collision });
      return;
    }
    if (app.config.upmixEnabled) {
      const eligible = app.config.upmixTracks.filter(({ role, index }) =>
        app.config.outputTracks.some((track) => track.role === role && track.index === index));
      if (!eligible.length || eligible.length !== app.config.upmixTracks.length) {
        app.say({ kind: "error", text: copy.upmix.invalid });
        app.setStep("output");
        return;
      }
      if (app.config.upmixCodec === "flac" && /\.(mp4|m4v)$/i.test(app.config.output)) {
        app.say({ kind: "error", text: copy.upmix.incompatible });
        app.setStep("output");
        return;
      }
    }
    const derived = deriveLegacyFields(app.config, app.probeRef, app.probeForeign);
    if (app.config.kind === "batch" && !app.config.batchId) {
      extra = { ...extra, batchId: crypto.randomUUID() };
    }
    const unvalidated = app.config.outputTracks.some((item) =>
      !app.config.diagnosticTracks.some((diag) => diag.role === item.role && diag.index === item.index),
    );
    if (unvalidated && !app.config.skipDiagnostic) {
      app.say({ kind: "warning", text: copy.wizard.unvalidatedFinal });
    }
    setSubmitting(true);
    app.setBusy(label);
    try {
      const payload = { ...app.config, ...derived, ...extra };
      logEvent("INFO", "ui", go === "diagnostics" ? "job.analyze" : "job.enqueue", label, {
        reviewBeforeRender: payload.reviewBeforeRender === true,
        pauseAfter: payload.pauseAfter || "",
      });
      const result = await startJob(payload);
      if (!result.ok) {
        app.say({ kind: "error", text: `${label}: ${result.error.message}` });
        return;
      }
      await app.refreshJobs();
      const id = typeof result.id === "string" ? result.id : "";
      if (go === "diagnostics" && id) app.setActiveJobId(id);
      app.setScreen(go === "diagnostics" && id ? "diagnostics" : "queue");
    } catch (error) {
      app.say({ kind: "error", text: String(error) });
    } finally {
      setSubmitting(false);
      app.setBusy("");
    }
  }

  const advanced = hasAdvancedOptions(app.config);

  return <div className="wizard">
    <header className="toolbar">
      <Steps step={app.step} copy={copy} onGo={(id) => go(id as WizardStep)} />
      <div className="actions">
        <button type="button" aria-pressed={app.config.kind === "single"} onClick={() => app.patch({ kind: "single" })}>{copy.wizard.single}</button>
        <button type="button" aria-pressed={app.config.kind === "batch"} onClick={() => app.patch({ kind: "batch" })}>{copy.wizard.batch}</button>
      </div>
    </header>
    {app.busy && <p role="status">{app.busy}</p>}
    {errors.length > 0 && app.step !== "review" && <div ref={firstError} tabIndex={-1}><Notice kind="error" text={errors[0]} locale={app.locale ?? "pt"} /></div>}
    {app.step === "output" && app.mode === "simple" && advanced && <Notice kind="info" text={copy.mode.advanced} locale={app.locale ?? "pt"} />}

    {app.step === "files" && app.config.kind === "single" && <>
      <p className="muted">{copy.wizard.probeHint}</p>
      <div className="grid-3">
        <div onMouseEnter={() => { hover.current = "ref"; }} onMouseLeave={() => { hover.current = null; }}>
          <DropZone label={copy.wizard.ref} path={app.config.ref} hint={copy.common.chooseFile} onPick={() => void choose("ref")} onHover={(on) => { hover.current = on ? "ref" : null; }} />
        </div>
        <div onMouseEnter={() => { hover.current = "foreign"; }}>
          <DropZone label={copy.wizard.foreign} path={app.config.foreign} hint={copy.common.chooseFile} onPick={() => void choose("foreign")} onHover={(on) => { hover.current = on ? "foreign" : null; }} />
        </div>
        <div>
          <DropZone label={`${copy.wizard.subtitle} (${copy.common.optional})`} path={app.config.subtitle} hint={copy.common.chooseFile} onPick={() => void choose("subtitle")} onHover={(on) => { hover.current = on ? "subtitle" : null; }} />
        </div>
      </div>
    </>}

    {app.step === "files" && app.config.kind === "batch" && <>
      <div className="grid-2">
        <DropZone label={copy.wizard.refDir} path={app.config.refDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("refDir")} missing={!app.config.refDir} />
        <DropZone label={copy.wizard.foreignDir} path={app.config.foreignDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("foreignDir")} missing={!app.config.foreignDir} />
      </div>
      <DropZone label={copy.wizard.outputDir} path={app.config.outputDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("outputDir")} missing={!app.config.outputDir} />
      <p className="muted">{copy.wizard.outputDirHint}</p>
      <section className="panel">
        <h2>{copy.batch.preview}</h2>
        {!batch && <p className="muted">{copy.batch.empty}</p>}
        {batch && (batch.duplicateRef || batch.duplicateForeign) && <Notice kind="error" text={copy.batch.duplicate} locale={app.locale ?? "pt"} />}
        {batch && !batch.duplicateRef && !batch.duplicateForeign && <>
          <p>{copy.batch.pairs}: {batch.pairs.length}</p>
          {batch.pairs.length > 0 && <table>
            <thead><tr><th>ID</th><th>{copy.wizard.ref}</th><th>{copy.wizard.foreign}</th><th>{copy.wizard.outputFile}</th></tr></thead>
            <tbody>{batch.pairs.map((row) => <tr key={row.id}><td>{row.id}</td><td>{row.ref}</td><td>{row.foreign}</td><td>{row.output}</td></tr>)}</tbody>
          </table>}
          {batch.unmatchedRef.length > 0 && <p>{copy.batch.unmatchedRef}: {batch.unmatchedRef.join(", ")}</p>}
          {batch.unmatchedForeign.length > 0 && <p>{copy.batch.unmatchedForeign}: {batch.unmatchedForeign.join(", ")}</p>}
          {(batch.ignoredRef.length > 0 || batch.ignoredForeign.length > 0) && <p className="muted">{copy.batch.ignored}: {[...batch.ignoredRef, ...batch.ignoredForeign].join(", ") || copy.common.empty}</p>}
        </>}
      </section>
      <label className="check"><input type="checkbox" checked={app.config.overwrite} onChange={(e) => app.patch({ overwrite: e.target.checked })} /> {copy.wizard.overwrite}</label>
    </>}

    {app.step === "tracks" && <>
      <p className="muted track-help">{app.config.kind === "batch" ? copy.wizard.batchTrackSample : copy.wizard.trackHelp} {copy.wizard.trackMetaHint}</p>
      <div className="track-panels">
      <section className="panel">
        <h2>{copy.wizard.ref}</h2>
        {app.probeRef?.ok
          ? <ProbeMeta result={app.probeRef} locale={app.locale ?? "pt"} copy={copy} />
          : <p className="muted">{copy.wizard.probeHint}</p>}
        <AudioTrackTable
          role="ref"
          probe={app.probeRef}
          diagnostic={app.config.diagnosticTracks}
          output={app.config.outputTracks}
          meta={app.config.trackMeta ?? []}
          locale={app.locale ?? "pt"}
          copy={copy}
          onToggle={(list, index) => app.patch((current) => ({
            [list === "diagnostic" ? "diagnosticTracks" : "outputTracks"]:
              toggleTrack(list === "diagnostic" ? current.diagnosticTracks : current.outputTracks, "ref", index),
            skipDiagnostic: list === "diagnostic" ? false : current.skipDiagnostic,
          }))}
          onMeta={(index, patch) => app.patch((current) => ({
            trackMeta: upsertTrackMeta(current.trackMeta, "ref", index, patch),
          }))}
        />
      </section>
      <section className="panel">
        <h2>{copy.wizard.foreign}</h2>
        {app.probeForeign?.ok
          ? <ProbeMeta result={app.probeForeign} locale={app.locale ?? "pt"} copy={copy} />
          : <p className="muted">{copy.wizard.probeHint}</p>}
        <AudioTrackTable
          role="foreign"
          probe={app.probeForeign}
          diagnostic={app.config.diagnosticTracks}
          output={app.config.outputTracks}
          meta={app.config.trackMeta ?? []}
          locale={app.locale ?? "pt"}
          copy={copy}
          onToggle={(list, index) => app.patch((current) => ({
            [list === "diagnostic" ? "diagnosticTracks" : "outputTracks"]:
              toggleTrack(list === "diagnostic" ? current.diagnosticTracks : current.outputTracks, "foreign", index),
            skipDiagnostic: list === "diagnostic" ? false : current.skipDiagnostic,
          }))}
          onMeta={(index, patch) => app.patch((current) => ({
            trackMeta: upsertTrackMeta(current.trackMeta, "foreign", index, patch),
          }))}
        />
      </section>
    </div>
    </>}

    {app.step === "output" && <>
      <section className="panel">
        <h2>{copy.wizard.interfaceMode}</h2>
        <p className="muted">{copy.mode.outputHint}</p>
        <div className="actions">
          <button type="button" aria-pressed={app.mode === "simple"} onClick={() => app.setMode("simple")}>{copy.mode.simple}</button>
          <button type="button" aria-pressed={app.mode === "pro"} onClick={() => app.setMode("pro")}>{copy.mode.pro}</button>
        </div>
      </section>
      <section className="panel">
        <h2>{copy.upmix.title}</h2>
        <label className="check">
          <input type="checkbox" checked={app.config.upmixEnabled} onChange={(e) => app.patch({ upmixEnabled: e.target.checked })} />
          {copy.upmix.enable}
        </label>
        {app.config.upmixEnabled && <>
          <Field label={copy.upmix.codec}>
            <select value={app.config.upmixCodec} onChange={(e) => app.patch({ upmixCodec: e.target.value as JobConfig["upmixCodec"] })}>
              <option value="eac3">Dolby Digital Plus (E-AC-3) 5.1</option>
              <option value="ac3">Dolby Digital (AC-3) 5.1</option>
              <option value="aac">AAC 5.1</option>
              <option value="flac" disabled={/\.(mp4|m4v)$/i.test(app.config.output)}>FLAC 5.1</option>
            </select>
          </Field>
          {app.config.upmixCodec !== "flac" && <Field label={copy.upmix.bitrate}>
            <select value={app.config.upmixBitrate} onChange={(e) => app.patch({ upmixBitrate: Number(e.target.value) })}>
              {[192, 224, 256, 320, 384, 448, 512, 576, 640].map((rate) => <option key={rate} value={rate}>{rate} kb/s</option>)}
            </select>
          </Field>}
          <label className="check">
            <input type="checkbox" checked={app.config.upmixKeepStereo} onChange={(e) => app.patch({ upmixKeepStereo: e.target.checked })} />
            {copy.upmix.keepStereo}
          </label>
          <>
            <p className="muted">{app.config.kind === "batch" ? copy.upmix.batch : copy.upmix.select}</p>
            {app.config.outputTracks.map(({ role, index }) => {
              const probe = role === "ref" ? app.probeRef : app.probeForeign;
              const track = probe?.ok ? probe.streams.find((item) => item.index === index && item.type === "audio") : undefined;
              if (!track) return null;
              const stereo = track.channels === 2 && (!track.channelLayout || track.channelLayout === "stereo");
              const selected = app.config.upmixTracks.some((item) => item.role === role && item.index === index);
              return <label className="check" key={`${role}:${index}`}>
                <input type="checkbox" disabled={!stereo} checked={stereo && selected}
                  onChange={() => app.patch({ upmixTracks: toggleTrack(app.config.upmixTracks, role, index) })} />
                {role === "ref" ? copy.upmix.reference : copy.upmix.foreign} #{index} · {track.language || "und"} · {track.title || track.codec} · {track.channelLayout || track.channels || "?"}
                {selected && stereo ? ` → ${app.config.upmixCodec.toUpperCase()} 5.1` : ""}
              </label>;
            })}
          </>
        </>}
      </section>
      {app.config.kind === "batch" && <section className="panel">
        <h2>{copy.wizard.outputDir}</h2>
        <p className="muted">{copy.wizard.outputDirHint}</p>
        <DropZone label={copy.wizard.outputDir} path={app.config.outputDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("outputDir")} missing={!app.config.outputDir} />
      </section>}
      {app.config.kind === "single" && <section className="panel">
        <h2>{copy.wizard.outputFile}</h2>
        <p className="muted">{copy.wizard.mkv}</p>
        <div className="row">
          <input className="grow" value={app.config.output} onChange={(e) => app.patch({ output: e.target.value })} />
          <button type="button" onClick={() => void choose("output")}>{copy.common.browse}</button>
        </div>
        {collision && <Notice kind="warning" text={copy.wizard.collision} locale={app.locale ?? "pt"} />}
        {app.config.kind === "single" && collision && <label className="check"><input type="checkbox" checked={app.config.overwrite} onChange={(e) => app.patch({ overwrite: e.target.checked })} /> {copy.wizard.overwrite}</label>}
      </section>}
      <section className="panel">
        <h2>{copy.wizard.essential}</h2>
        <label className="check"><input type="checkbox" checked={app.config.noSubtitles} onChange={(e) => app.patch({ noSubtitles: e.target.checked })} /> {copy.wizard.noSubtitles}</label>
        {app.config.kind === "batch" && <label className="check"><input type="checkbox" checked={app.config.overwrite} onChange={(e) => app.patch({ overwrite: e.target.checked })} /> {copy.wizard.overwrite}</label>}
      </section>
      {app.mode === "pro" && <>
        <fieldset className="panel"><legend>{copy.wizard.matching}</legend>
          <div className="grid-2">
            <Field label={copy.flags.sceneThreshold}><input type="number" step="0.01" value={app.config.sceneThreshold} onChange={(e) => app.patch({ sceneThreshold: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.matchThreshold}><input type="number" step="0.01" value={app.config.matchThreshold} onChange={(e) => app.patch({ matchThreshold: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.similarityThreshold}><input type="number" value={app.config.similarityThreshold} onChange={(e) => app.patch({ similarityThreshold: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.forceSyncPoints}><input value={app.config.forceSyncPoints} onChange={(e) => app.patch({ forceSyncPoints: e.target.value })} placeholder="HH:MM:SS:MS>HH:MM:SS:MS" /></Field>
          </div>
          <label className="check"><input type="checkbox" checked={app.config.precise} onChange={(e) => app.patch({ precise: e.target.checked })} /> {copy.flags.precise}</label>
          <label className="check"><input type="checkbox" checked={app.config.keepAspect} onChange={(e) => app.patch({ keepAspect: e.target.checked })} /> {copy.flags.keepAspect}</label>
          <label className="check"><input type="checkbox" checked={app.config.forceSyncOnly} onChange={(e) => app.patch({ forceSyncOnly: e.target.checked })} /> {copy.flags.forceSyncOnly}</label>
        </fieldset>
        <fieldset className="panel"><legend>{copy.wizard.uniform}</legend>
          <div className="grid-2">
            <Field label={copy.flags.uniformInterval}><input type="number" step="1" value={app.config.uniformInterval} onChange={(e) => app.patch({ uniformInterval: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.uniformCropCenter}><input type="number" step="0.05" value={app.config.uniformCropCenter} onChange={(e) => app.patch({ uniformCropCenter: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.uniformRefAspect}><input value={app.config.uniformRefAspect} onChange={(e) => app.patch({ uniformRefAspect: e.target.value })} placeholder="16:9" /></Field>
            <Field label={copy.flags.uniformForeignAspect}><input value={app.config.uniformForeignAspect} onChange={(e) => app.patch({ uniformForeignAspect: e.target.value })} placeholder="16:9" /></Field>
            <Field label={copy.flags.uniformMatchThreshold}><input type="number" step="0.01" value={app.config.uniformMatchThreshold} onChange={(e) => app.patch({ uniformMatchThreshold: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.uniformMinVariance}><input type="number" value={app.config.uniformMinVariance} onChange={(e) => app.patch({ uniformMinVariance: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.uniformMinBlur}><input type="number" value={app.config.uniformMinBlur} onChange={(e) => app.patch({ uniformMinBlur: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.uniformMinEdges}><input type="number" value={app.config.uniformMinEdges} onChange={(e) => app.patch({ uniformMinEdges: Number(e.target.value) })} /></Field>
          </div>
        </fieldset>
        <fieldset className="panel"><legend>{copy.wizard.audio}</legend>
          <div className="grid-2">
            <Field label={copy.flags.dbThreshold}><input type="number" value={app.config.dbThreshold} onChange={(e) => app.patch({ dbThreshold: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.minSegmentDuration}><input type="number" step="0.1" value={app.config.minSegmentDuration} onChange={(e) => app.patch({ minSegmentDuration: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.firstSegmentAdjust}><input type="number" value={app.config.firstSegmentAdjust} onChange={(e) => app.patch({ firstSegmentAdjust: Number(e.target.value) })} /></Field>
            <Field label={copy.flags.lastSegmentAdjust}><input type="number" value={app.config.lastSegmentAdjust} onChange={(e) => app.patch({ lastSegmentAdjust: Number(e.target.value) })} /></Field>
          </div>
        </fieldset>
        <fieldset className="panel"><legend>{copy.wizard.mux}</legend>
          <div className="grid-2">
            <Field label={copy.flags.muxCodec}><input value={app.config.muxCodec} onChange={(e) => app.patch({ muxCodec: e.target.value })} /></Field>
            <Field label={copy.flags.muxBitrate}><input value={app.config.muxBitrate} onChange={(e) => app.patch({ muxBitrate: e.target.value })} /></Field>
            <Field label={copy.flags.outputAudio}><input value={app.config.outputAudio} onChange={(e) => app.patch({ outputAudio: e.target.value })} /></Field>
            <Field label={copy.flags.outputCsv}><input value={app.config.outputCsv} onChange={(e) => app.patch({ outputCsv: e.target.value })} /></Field>
            <Field label={copy.flags.qcDir}><input value={app.config.qcDir} onChange={(e) => app.patch({ qcDir: e.target.value })} /></Field>
          </div>
          <label className="check"><input type="checkbox" checked={app.config.cleanTrackNames} onChange={(e) => app.patch({ cleanTrackNames: e.target.checked })} /> {copy.flags.cleanTrackNames}</label>
          <label className="check"><input type="checkbox" checked={app.config.extractAudio} onChange={(e) => app.patch({ extractAudio: e.target.checked })} /> {copy.flags.extractAudio}</label>
          <label className="check"><input type="checkbox" checked={app.config.extractSubtitles} onChange={(e) => app.patch({ extractSubtitles: e.target.checked })} /> {copy.flags.extractSubtitles}</label>
          <label className="check"><input type="checkbox" checked={app.config.deleteAfterExtract} onChange={(e) => app.patch({ deleteAfterExtract: e.target.checked })} /> {copy.flags.deleteAfterExtract}</label>
        </fieldset>
        <fieldset className="panel"><legend>{copy.wizard.cache}</legend>
          <label className="check"><input type="checkbox" checked={app.config.useCache} onChange={(e) => app.patch({ useCache: e.target.checked })} /> {copy.flags.useCache}</label>
          <label className="check"><input type="checkbox" checked={app.config.lowMemory} onChange={(e) => app.patch({ lowMemory: e.target.checked })} /> {copy.flags.lowMemory}</label>
          <Field label={copy.flags.maxWorkers}><input type="number" value={app.config.maxWorkers} onChange={(e) => app.patch({ maxWorkers: Number(e.target.value) })} /></Field>
          <Field label={copy.wizard.gpu}>
            <select value={app.config.hwaccel} onChange={(e) => app.patch({ hwaccel: e.target.value as JobConfig["hwaccel"] })}>
              <option value="inherit">{copy.wizard.gpuInherit}</option>
              <option value="auto">{copy.wizard.gpuAuto}</option>
              <option value="cpu">{copy.wizard.gpuCpu}</option>
              <option value="gpu">{copy.wizard.gpuGpu}</option>
            </select>
          </Field>
        </fieldset>
      </>}
    </>}

    {app.step === "review" && <section className="panel">
      <h2>{copy.wizard.review}</h2>
      {errors.length > 0 && <div ref={firstError} tabIndex={-1}><Notice kind="error" text={copy.wizard.firstError + " " + errors[0]} locale={app.locale ?? "pt"} /></div>}
      {app.config.kind === "batch" && <>
        <DropZone label={copy.wizard.outputDir} path={app.config.outputDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("outputDir")} missing={!app.config.outputDir} />
        <p className="muted">{copy.wizard.outputDirHint}</p>
      </>}
      <dl className="review">
        <div><dt>{copy.wizard.entries}</dt><dd className="path">{app.config.kind === "batch" ? `${app.config.refDir} + ${app.config.foreignDir}` : `${app.config.ref} → ${app.config.foreign}`}</dd></div>
        <div><dt>{copy.wizard.destination}</dt><dd className="path">{app.config.kind === "batch" ? app.config.outputDir : app.config.output}</dd></div>
        <div>
          <dt>{copy.wizard.estimatedOutput}</dt>
          <dd>{plan
            ? `${formatBytes(plan.outputBytes, app.locale ?? "pt")} (${copy.wizard.fileCount(plan.fileCount)})`
            : copy.wizard.measuring}</dd>
        </div>
        <div>
          <dt>{copy.wizard.estimatedWork}</dt>
          <dd>{plan ? formatBytes(plan.workBytes, app.locale ?? "pt") : copy.wizard.measuring}</dd>
        </div>
        <div>
          <dt>{copy.wizard.estimatedTime}</dt>
          <dd>{plan
            ? `${formatEta(plan.totalSeconds, app.locale ?? "pt")} · ${copy.wizard.etaConcurrency(app.prefs.concurrency)}`
            : copy.wizard.measuring}</dd>
        </div>
        <div><dt>{copy.wizard.diagnostic}</dt><dd>{app.config.skipDiagnostic ? copy.wizard.skipDiagnosticConfirm : summarizeTracks(app.config.diagnosticTracks, app.probeRef, app.probeForeign, app.locale ?? "pt", copy.wizard.unnamedLang, copy.wizard.unnamedTitle, app.config.trackMeta)}</dd></div>
        <div><dt>{copy.wizard.finalFile}</dt><dd>{summarizeTracks(app.config.outputTracks, app.probeRef, app.probeForeign, app.locale ?? "pt", copy.wizard.unnamedLang, copy.wizard.unnamedTitle, app.config.trackMeta)}</dd></div>
        {collision && <div><dt>{copy.common.warning}</dt><dd>{copy.wizard.collision}</dd></div>}
        {app.config.subtitle && <div><dt>{copy.wizard.subtitle}</dt><dd className="path">{app.config.subtitle}</dd></div>}
        {advanced && <div><dt>{copy.mode.advanced}</dt><dd>{copy.mode.pro}</dd></div>}
      </dl>
      <div className="actions">
        <button type="button" className="primary" disabled={submitting || errors.length > 0} title={copy.wizard.analyzeHint} onClick={() => void engineAction(copy.wizard.analyze, "diagnostics", { reviewBeforeRender: true, pauseAfter: "matching" })}>{copy.wizard.analyze}</button>
        <button type="button" className="primary" disabled={submitting || errors.length > 0} title={copy.wizard.enqueueHint} onClick={() => void engineAction(app.config.kind === "batch" ? copy.batch.enqueue : copy.wizard.enqueue, "queue", { reviewBeforeRender: false, pauseAfter: "" })}>{app.config.kind === "batch" ? copy.batch.enqueue : copy.wizard.enqueue}</button>
        <button type="button" onClick={() => { app.saveProject(); app.addDraftToQueue(); }}>{copy.wizard.saveDraft}</button>
      </div>
      <p className="muted">{copy.wizard.analyzeHint}</p>
      <p className="muted">{copy.wizard.enqueueHint}</p>
    </section>}

    <footer className="toolbar">
      <button type="button" onClick={() => {
        const order: WizardStep[] = ["files", "tracks", "output", "review"];
        const index = order.indexOf(app.step);
        if (index > 0) app.setStep(order[index - 1]);
      }} disabled={app.step === "files"}>{copy.common.back}</button>
      {app.step !== "review" && <button type="button" className="primary" onClick={next}>{copy.common.next}</button>}
      <button type="button" onClick={() => app.resetDraft()}>{copy.common.cancel}</button>
    </footer>
    {skipPrompt && <dialog className="modal" open role="dialog" aria-modal="true" aria-labelledby="skip-diag-title" onClick={() => setSkipPrompt(false)}>
      <section className="panel" onClick={(event) => event.stopPropagation()}>
        <h2 id="skip-diag-title">{copy.wizard.skipDiagnosticTitle}</h2>
        <p>{copy.wizard.skipDiagnosticBody}</p>
        <div className="actions">
          <button type="button" onClick={() => setSkipPrompt(false)}>{copy.common.cancel}</button>
          <button type="button" className="primary" onClick={() => {
            app.patch({ skipDiagnostic: true, diagnosticTracks: [] });
            setSkipPrompt(false);
            const order: WizardStep[] = ["files", "tracks", "output", "review"];
            const index = order.indexOf(app.step);
            if (index >= 0 && index < order.length - 1) app.setStep(order[index + 1]);
          }}>{copy.wizard.skipDiagnosticConfirm}</button>
        </div>
      </section>
    </dialog>}
  </div>;
}
