import type { ReactNode } from "react";
import { t } from "./i18n";
import type { Copy } from "./i18n";
import type { Locale, ProbeOk, Stream } from "./types";

export function Notice({ kind, text, locale }: { kind: "error" | "warning" | "info" | "unavailable"; text: string; locale?: "pt" | "en" }) {
  const copy = t(locale ?? "pt");
  const label = { error: copy.common.error, warning: copy.common.warning, info: copy.common.info, unavailable: copy.common.unavailable }[kind];
  return <p className={`notice ${kind}`} role={kind === "error" ? "alert" : "status"}>
    <strong>{label}:</strong> {text}
  </p>;
}

export function Field({ label, hint, children }: { label: string; hint?: string; children: ReactNode }) {
  return <label className="field">
    <span>{label}</span>
    {children}
    {hint && <small>{hint}</small>}
  </label>;
}

export function DropZone({
  label, path, hint, onPick, onHover, disabled,
}: {
  label: string; path: string; hint: string; onPick: () => void; onHover?: (on: boolean) => void; disabled?: boolean;
}) {
  return <section
    className={`panel drop ${path ? "filled" : ""}`}
    onDragEnter={() => onHover?.(true)}
    onDragLeave={() => onHover?.(false)}
    onDrop={() => onHover?.(false)}
  >
    <h2>{label}</h2>
    <button type="button" className="primary" onClick={onPick} disabled={disabled}>{hint}</button>
    {path ? <p className="path">{path}</p> : <p className="muted">{disabled ? "\u00a0" : "\u00a0"}</p>}
  </section>;
}

export function ProbeTable({ result, locale, copy }: { result: ProbeOk; locale: Locale; copy: Copy }) {
  const duration = result.durationSeconds === null
    ? copy.common.empty
    : `${new Intl.NumberFormat(locale === "pt" ? "pt-BR" : "en", { maximumFractionDigits: 2 }).format(result.durationSeconds)} s`;
  return <>
    <dl>
      <div><dt>{copy.wizard.format}</dt><dd>{result.format}</dd></div>
      <div><dt>{copy.wizard.duration}</dt><dd>{duration}</dd></div>
      <div><dt>{copy.wizard.chapters}</dt><dd>{result.chapterCount}</dd></div>
    </dl>
    <StreamTable streams={result.streams} copy={copy} />
  </>;
}

export function StreamTable({ streams, copy }: { streams: Stream[]; copy: Copy }) {
  return <table>
    <thead>
      <tr>
        <th>{copy.wizard.index}</th>
        <th>{copy.wizard.type}</th>
        <th>{copy.wizard.codec}</th>
        <th>{copy.wizard.lang}</th>
        <th>{copy.wizard.title}</th>
      </tr>
    </thead>
    <tbody>
      {streams.map((stream) => <tr key={stream.index}>
        <td>{stream.index}</td>
        <td>{stream.type}</td>
        <td>{stream.codec}</td>
        <td>{stream.language ?? copy.common.empty}</td>
        <td>{stream.title ?? copy.common.empty}</td>
      </tr>)}
    </tbody>
  </table>;
}

export function Steps({ step, copy, onGo }: { step: string; copy: ReturnType<typeof t>; onGo: (id: string) => void }) {
  const items = [
    ["files", copy.wizard.files],
    ["tracks", copy.wizard.tracks],
    ["output", copy.wizard.output],
    ["review", copy.wizard.review],
  ] as const;
  return <ol className="steps">
    {items.map(([id, label]) => <li key={id}>
      <button type="button" aria-current={step === id ? "step" : undefined} onClick={() => onGo(id)}>{label}</button>
    </li>)}
  </ol>;
}
