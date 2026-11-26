import { useState } from "react";
import { approveReview, generatePreview, recalculateReview } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { fileName } from "../types";

export function Diagnostics() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const [filter, setFilter] = useState<"all" | "warnings" | "errors">("all");
  const [playhead, setPlayhead] = useState(0);

  function blocked(label: string) {
    app.say({ kind: "unavailable", text: `${label}: ${copy.unavailable}` });
  }

  return <div className="diagnostics">
    <p className="muted">{fileName(app.config.ref) || copy.diagnostics.emptyAnchors}</p>
    <div className="actions">
      <button type="button" className="primary" onClick={() => { void approveReview(""); blocked(copy.diagnostics.approve); }}>{copy.diagnostics.approve}</button>
      <button type="button" onClick={() => { void recalculateReview(""); blocked(copy.diagnostics.recalculate); }}>{copy.diagnostics.recalculate}</button>
      <button type="button" onClick={() => { void generatePreview(""); blocked(copy.diagnostics.player); }}>{copy.diagnostics.add}</button>
      <button type="button" disabled>{copy.diagnostics.edit}</button>
      <button type="button" disabled>{copy.diagnostics.delete}</button>
      <button type="button" disabled>{copy.diagnostics.undo}</button>
    </div>

    <section className="panel player">
      <h2>{copy.diagnostics.player}</h2>
      <div className="stage" role="img" aria-label={copy.diagnostics.noPreview}>
        <p>{copy.diagnostics.noPreview}</p>
      </div>
      <div className="row">
        <button type="button" onClick={() => blocked(copy.diagnostics.play)}>{copy.diagnostics.play}</button>
        <button type="button" onClick={() => blocked(copy.diagnostics.pause)}>{copy.diagnostics.pause}</button>
        <label className="grow">{copy.diagnostics.seek}
          <input type="range" min={0} max={1000} value={playhead} onChange={(e) => setPlayhead(Number(e.target.value))} aria-valuetext={`${(playhead / 1000).toFixed(2)}`} />
        </label>
      </div>
    </section>

    <section className="panel">
      <h2>{copy.diagnostics.timeline}</h2>
      <div className="timeline" aria-hidden="true">
        <span className="playhead" style={{ left: `${playhead / 10}%` }} />
      </div>
      <h3>{copy.diagnostics.tabular}</h3>
      <table>
        <thead><tr><th>{copy.diagnostics.refTime}</th><th>{copy.wizard.type}</th><th>{copy.common.name}</th></tr></thead>
        <tbody><tr><td colSpan={3}>{copy.diagnostics.noMap}</td></tr></tbody>
      </table>
    </section>

    <div className="grid-2">
      <section className="panel">
        <h2>{copy.diagnostics.anchors}</h2>
        <table>
          <thead><tr><th>{copy.diagnostics.origin}</th><th>{copy.diagnostics.refTime}</th><th>{copy.diagnostics.foreignTime}</th><th>{copy.diagnostics.score}</th><th>{copy.diagnostics.state}</th></tr></thead>
          <tbody><tr><td colSpan={5}>{copy.diagnostics.emptyAnchors}</td></tr></tbody>
        </table>
      </section>
      <section className="panel">
        <h2>{copy.diagnostics.segments}</h2>
        <table>
          <thead><tr><th>#</th><th>{copy.diagnostics.refTime}</th><th>{copy.diagnostics.foreignTime}</th></tr></thead>
          <tbody><tr><td colSpan={3}>{copy.diagnostics.emptySegments}</td></tr></tbody>
        </table>
      </section>
    </div>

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
      <p className="muted">{copy.diagnostics.emptyLog}</p>
    </section>
  </div>;
}
