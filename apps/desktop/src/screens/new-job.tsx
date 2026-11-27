import { useEffect, useRef, useState } from "react";
import { setDropHandler } from "../drops";
import { listMediaFiles, pathStat, pickFile, pickFolder, pickSave, probeMedia, startJob } from "../engine";
import { t } from "../i18n";
import { pairEpisodeFiles, type PairPreview } from "../pairing";
import { useApp } from "../state";
import { hasAdvancedOptions, isSubtitlePath, isVideoPath, suggestOutput, type JobConfig, type WizardStep } from "../types";
import { DropZone, Field, Notice, ProbeTable, Steps } from "../widgets";

const VIDEO = [{ name: "Video", extensions: ["mkv", "mp4", "avi", "mov", "ts", "webm"] }];
const SUB = [{ name: "Subtitle", extensions: ["srt", "ass", "ssa"] }];

export function NewJob() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const hover = useRef<"ref" | "foreign" | "subtitle" | "output" | null>(null);
  const [batch, setBatch] = useState<PairPreview | null>(null);
  const [collision, setCollision] = useState(false);
  const [submitting, setSubmitting] = useState(false);
  const firstError = useRef<HTMLParagraphElement>(null);
  const probeGen = useRef(0);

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

  async function inspect(role: "ref" | "foreign", path: string) {
    const gen = ++probeGen.current;
    app.setBusy(copy.wizard.reading);
    app.clearNotice();
    try {
      const result = await probeMedia(path);
      if (gen !== probeGen.current) return;
      if (role === "ref") app.setProbeRef(result);
      else app.setProbeForeign(result);
      if (!result.ok) app.say({ kind: "error", text: result.error.message });
    } catch (error) {
      if (gen !== probeGen.current) return;
      app.say({ kind: "error", text: String(error) });
    } finally {
      if (gen === probeGen.current) app.setBusy("");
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
      const extra: Partial<JobConfig> = { [role]: path };
      if (role === "ref" && !app.config.output) extra.output = suggestOutput(path);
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
      app.patch({ ref: videos[0], output: app.config.output || suggestOutput(videos[0]) });
      return;
    }
    if (zone === "foreign" && videos[0]) {
      app.patch({ foreign: videos[0] });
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
    if (app.config.ref) void inspect("ref", app.config.ref);
  }, [app.config.ref]);
  useEffect(() => {
    if (app.config.foreign) void inspect("foreign", app.config.foreign);
  }, [app.config.foreign]);

  const errors: string[] = [];
  if (app.config.kind === "single") {
    if (!app.config.ref) errors.push(copy.wizard.missingRef);
    if (!app.config.foreign) errors.push(copy.wizard.missingForeign);
    if (!app.config.output) errors.push(copy.wizard.missingOutput);
  } else {
    if (!app.config.refDir) errors.push(copy.wizard.missingRef);
    if (!app.config.foreignDir) errors.push(copy.wizard.missingForeign);
    if (!app.config.outputDir) errors.push(copy.wizard.missingOutput);
    if (batch?.duplicateRef || batch?.duplicateForeign) errors.push(copy.batch.duplicate);
    if (batch && batch.pairs.length === 0 && !batch.duplicateRef && !batch.duplicateForeign) errors.push(copy.batch.none);
  }
  if (app.step !== "files" && !app.config.foreignLang.trim()) errors.push(copy.wizard.missingLang);

  function go(step: WizardStep) {
    app.setStep(step);
  }

  function next() {
    const order: WizardStep[] = ["files", "tracks", "output", "review"];
    const index = order.indexOf(app.step);
    if (app.step === "files" && errors.includes(copy.wizard.missingRef)) {
      app.say({ kind: "error", text: errors[0] });
      firstError.current?.focus();
      return;
    }
    if (index < order.length - 1) app.setStep(order[index + 1]);
  }

  async function engineAction(label: string, go: "diagnostics" | "queue", extra?: Partial<JobConfig>) {
    if (errors.length || submitting) {
      firstError.current?.focus();
      return;
    }
    if (app.config.kind === "single" && collision && !app.config.overwrite) {
      app.say({ kind: "error", text: copy.wizard.collision });
      return;
    }
    setSubmitting(true);
    app.setBusy(label);
    try {
      const result = await startJob({ ...app.config, ...extra });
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
    {errors.length > 0 && app.step !== "files" && app.step !== "review" && <div ref={firstError} tabIndex={-1}><Notice kind="error" text={errors[0]} locale={app.locale ?? "pt"} /></div>}
    {app.mode === "simple" && advanced && <Notice kind="info" text={copy.mode.advanced} locale={app.locale ?? "pt"} />}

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
      <div className="grid-3">
        <DropZone label={copy.wizard.refDir} path={app.config.refDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("refDir")} />
        <DropZone label={copy.wizard.foreignDir} path={app.config.foreignDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("foreignDir")} />
        <DropZone label={copy.wizard.outputDir} path={app.config.outputDir} hint={copy.common.chooseFolder} onPick={() => void chooseDir("outputDir")} />
      </div>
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

    {app.step === "tracks" && <div className="grid-2">
      <section className="panel">
        <h2>{copy.wizard.ref}</h2>
        {app.probeRef?.ok ? <ProbeTable result={app.probeRef} locale={app.locale ?? "pt"} copy={copy} /> : <p className="muted">{copy.wizard.probeHint}</p>}
        <Field label={copy.wizard.refLang}><input value={app.config.refLang} onChange={(e) => app.patch({ refLang: e.target.value })} /></Field>
        {app.mode === "pro" && <Field label={copy.flags.refStreamIdx} hint={copy.wizard.autoSelect}>
          <input value={app.config.refStreamIdx} onChange={(e) => app.patch({ refStreamIdx: e.target.value })} />
        </Field>}
      </section>
      <section className="panel">
        <h2>{copy.wizard.foreign}</h2>
        {app.probeForeign?.ok ? <ProbeTable result={app.probeForeign} locale={app.locale ?? "pt"} copy={copy} /> : <p className="muted">{copy.wizard.probeHint}</p>}
        <Field label={copy.wizard.foreignLang} hint={copy.wizard.missingLang}>
          <input value={app.config.foreignLang} onChange={(e) => app.patch({ foreignLang: e.target.value })} required />
        </Field>
        <Field label={copy.wizard.foreignTracks}>
          <select value={["primary", "all"].includes(app.config.foreignTracks) ? app.config.foreignTracks : "indices"}
            onChange={(e) => app.patch({ foreignTracks: e.target.value === "indices" ? "1" : e.target.value })}>
            <option value="primary">{copy.wizard.tracksPrimary}</option>
            <option value="all">{copy.wizard.tracksAll}</option>
            <option value="indices">{copy.wizard.tracksIndices}</option>
          </select>
        </Field>
        {!["primary", "all"].includes(app.config.foreignTracks) && <Field label={copy.wizard.tracksIndices}>
          <input value={app.config.foreignTracks} onChange={(e) => app.patch({ foreignTracks: e.target.value })} />
        </Field>}
        {app.mode === "pro" && <Field label={copy.flags.foreignStreamIdx}>
          <input value={app.config.foreignStreamIdx} onChange={(e) => app.patch({ foreignStreamIdx: e.target.value })} />
        </Field>}
      </section>
    </div>}

    {app.step === "output" && <>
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
        <label className="check"><input type="checkbox" checked={app.config.reviewBeforeRender} onChange={(e) => app.patch({ reviewBeforeRender: e.target.checked })} /> {copy.wizard.reviewToggle}</label>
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
        </fieldset>
      </>}
    </>}

    {app.step === "review" && <section className="panel">
      <h2>{copy.wizard.review}</h2>
      {errors.length > 0 && <div ref={firstError} tabIndex={-1}><Notice kind="error" text={copy.wizard.firstError + " " + errors[0]} locale={app.locale ?? "pt"} /></div>}
      <dl className="review">
        <div><dt>{copy.wizard.entries}</dt><dd className="path">{app.config.kind === "batch" ? `${app.config.refDir} + ${app.config.foreignDir}` : `${app.config.ref} → ${app.config.foreign}`}</dd></div>
        <div><dt>{copy.wizard.destination}</dt><dd className="path">{app.config.kind === "batch" ? app.config.outputDir : app.config.output}</dd></div>
        <div><dt>{copy.wizard.selectedTracks}</dt><dd>{app.config.refLang} / {app.config.foreignLang || copy.common.empty} · {app.config.foreignTracks}</dd></div>
        {collision && <div><dt>{copy.common.warning}</dt><dd>{copy.wizard.collision}</dd></div>}
        {app.config.subtitle && <div><dt>{copy.wizard.subtitle}</dt><dd className="path">{app.config.subtitle}</dd></div>}
        {advanced && <div><dt>{copy.mode.advanced}</dt><dd>{copy.mode.pro}</dd></div>}
      </dl>
      <div className="actions">
        <button type="button" className="primary" disabled={submitting} onClick={() => void engineAction(copy.wizard.analyze, "diagnostics", { reviewBeforeRender: true })}>{copy.wizard.analyze}</button>
        <button type="button" className="primary" disabled={submitting} onClick={() => void engineAction(app.config.kind === "batch" ? copy.batch.enqueue : copy.wizard.enqueue, "queue")}>{app.config.kind === "batch" ? copy.batch.enqueue : copy.wizard.enqueue}</button>
        <button type="button" onClick={() => { app.saveProject(); app.addDraftToQueue(); }}>{copy.wizard.saveDraft}</button>
      </div>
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
  </div>;
}
