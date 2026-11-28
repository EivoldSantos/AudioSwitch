import { useMemo, useState, type ReactNode } from "react";
import { t } from "./i18n";
import type { Copy } from "./i18n";
import { isoLanguage, isoLanguages } from "./iso-639-2";
import type { Locale, ProbeOk, ProbeResult, SelectedTrack, Stream, TrackMeta, TrackRole } from "./types";
import { audioStreams, effectiveLanguage, effectiveTitle, hasTrack } from "./track-selection";
import { wipePhraseMatches } from "./wipe-phrase";

export function Kebab({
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
      aria-controls={`kebab-menu-${id}`}
      onClick={(event) => {
        event.stopPropagation();
        setOpenId(open ? null : id);
      }}
      onKeyDown={(event) => {
        if (event.key === "ArrowDown" || event.key === "Enter" || event.key === " ") {
          event.preventDefault();
          setOpenId(id);
          requestAnimationFrame(() => {
            const first = document.querySelector<HTMLElement>(`#kebab-menu-${CSS.escape(id)} [role="menuitem"]:not([disabled])`);
            first?.focus();
          });
        }
        if (event.key === "Escape") setOpenId(null);
      }}
    >⋯</button>
    {open && <div
      id={`kebab-menu-${id}`}
      className="kebab-menu"
      role="menu"
      onKeyDown={(event) => {
        const items = Array.from(event.currentTarget.querySelectorAll<HTMLElement>('[role="menuitem"]:not([disabled])'));
        const index = items.indexOf(document.activeElement as HTMLElement);
        if (event.key === "ArrowDown") {
          event.preventDefault();
          items[(index + 1) % items.length]?.focus();
        } else if (event.key === "ArrowUp") {
          event.preventDefault();
          items[(index - 1 + items.length) % items.length]?.focus();
        } else if (event.key === "Home") {
          event.preventDefault();
          items[0]?.focus();
        } else if (event.key === "End") {
          event.preventDefault();
          items[items.length - 1]?.focus();
        } else if (event.key === "Escape") {
          event.preventDefault();
          setOpenId(null);
        }
      }}
    >{children}</div>}
  </div>;
}

export function ConfirmJobDelete({
  name,
  output,
  running,
  copy,
  onCancel,
  onConfirm,
}: {
  name: string;
  output?: string;
  running?: boolean;
  copy: Copy;
  onCancel: () => void;
  onConfirm: (deleteOutput: boolean) => void;
}) {
  const [deleteOutput, setDeleteOutput] = useState(Boolean(output));
  return <dialog className="modal" open role="dialog" aria-modal="true" aria-labelledby="delete-job-title" onClick={onCancel} onCancel={onCancel}>
    <section className="panel" onClick={(event) => event.stopPropagation()}>
      <h2 id="delete-job-title">{copy.queue.deleteJobTitle}</h2>
      <p>{copy.queue.deleteJobBody}</p>
      <p><strong>{name}</strong></p>
      {running && <p className="muted">{copy.queue.deleteRunning}</p>}
      {output ? <label className="check">
        <input type="checkbox" checked={deleteOutput} onChange={(event) => setDeleteOutput(event.target.checked)} />
        <span>{copy.queue.deleteOutput}<small className="path">{output}</small></span>
      </label> : null}
      <div className="actions">
        <button type="button" onClick={onCancel}>{copy.common.cancel}</button>
        <button type="button" className="danger" onClick={() => onConfirm(Boolean(output) && deleteOutput)}>{copy.queue.deleteJob}</button>
      </div>
    </section>
  </dialog>;
}

export function ConfirmWipeAll({
  copy,
  busy,
  onCancel,
  onConfirm,
}: {
  copy: Copy;
  busy?: boolean;
  onCancel: () => void;
  onConfirm: () => void;
}) {
  const [phrase, setPhrase] = useState("");
  const ready = wipePhraseMatches(phrase, copy.settings.clearAllPhrase);
  return <dialog className="modal" open role="dialog" aria-modal="true" aria-labelledby="wipe-all-title" onClick={onCancel} onCancel={onCancel}>
    <section className="panel" onClick={(event) => event.stopPropagation()}>
      <h2 id="wipe-all-title">{copy.settings.clearAllTitle}</h2>
      <p>{copy.settings.clearAllBody}</p>
      <Field label={copy.settings.clearAllPlaceholder}>
        <input
          value={phrase}
          autoComplete="off"
          autoCapitalize="off"
          spellCheck={false}
          disabled={busy}
          autoFocus
          onChange={(event) => setPhrase(event.target.value)}
          onKeyDown={(event) => {
            if (event.key === "Enter" && ready && !busy) onConfirm();
          }}
        />
      </Field>
      <div className="actions">
        <button type="button" onClick={onCancel} disabled={busy}>{copy.common.cancel}</button>
        <button type="button" className="danger" disabled={!ready || busy} onClick={onConfirm}>{copy.settings.clearAll}</button>
      </div>
    </section>
  </dialog>;
}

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
  label, path, hint, onPick, onHover, disabled, missing,
}: {
  label: string; path: string; hint: string; onPick: () => void; onHover?: (on: boolean) => void; disabled?: boolean; missing?: boolean;
}) {
  return <section
    className={`panel drop ${path ? "filled" : ""} ${missing ? "missing" : ""}`}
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
  return <>
    <ProbeMeta result={result} locale={locale} copy={copy} />
    <StreamTable streams={result.streams} copy={copy} />
  </>;
}

export function ProbeMeta({ result, locale, copy }: { result: ProbeOk; locale: Locale; copy: Copy }) {
  const duration = result.durationSeconds === null
    ? copy.common.empty
    : `${new Intl.NumberFormat(locale === "pt" ? "pt-BR" : "en", { maximumFractionDigits: 2 }).format(result.durationSeconds)} s`;
  const audio = audioStreams(result).length;
  return <dl className="file-meta">
    <div><dt>{copy.wizard.format}</dt><dd>{result.format}</dd></div>
    <div><dt>{copy.wizard.duration}</dt><dd>{duration}</dd></div>
    <div><dt>{copy.wizard.audioCount}</dt><dd>{audio}</dd></div>
    {result.chapterCount > 0 && <div><dt>{copy.wizard.chapters}</dt><dd>{result.chapterCount}</dd></div>}
  </dl>;
}

export function AudioTrackTable({
  role,
  probe,
  diagnostic,
  output,
  meta,
  locale,
  copy,
  onToggle,
  onMeta,
}: {
  role: TrackRole;
  probe: ProbeResult | null;
  diagnostic: SelectedTrack[];
  output: SelectedTrack[];
  meta: TrackMeta[];
  locale: Locale;
  copy: Copy;
  onToggle: (list: "diagnostic" | "output", index: number) => void;
  onMeta: (index: number, patch: Partial<Pick<TrackMeta, "language" | "title">>) => void;
}) {
  const streams = audioStreams(probe);
  const languages = useMemo(() => isoLanguages(locale), [locale]);
  if (!probe?.ok) return <p className="muted">{copy.wizard.noProbe}</p>;
  if (!streams.length) return <p className="muted">{copy.wizard.noAudio}</p>;
  return <table className="track-table">
    <thead>
      <tr>
        <th>{copy.wizard.index}</th>
        <th>{copy.wizard.codec}</th>
        <th>{copy.wizard.lang}</th>
        <th>{copy.wizard.trackName}</th>
        <th className="choice">{copy.wizard.diagnostic}</th>
        <th className="choice">{copy.wizard.finalFile}</th>
      </tr>
    </thead>
    <tbody>
      {streams.map((stream) => {
        const row = meta.find((item) => item.role === role && item.index === stream.index);
        const code = effectiveLanguage(stream, row);
        const extra = code && !languages.some((item) => item.code === code) ? isoLanguage(code) : undefined;
        const nameKey = locale === "en" ? "en" : "pt";
        return <tr key={`${role}-${stream.index}`}>
          <td>{stream.index}</td>
          <td>{stream.codec.toUpperCase()}</td>
          <td className="lang">
            <select
              aria-label={`${copy.wizard.lang}: ${stream.index}`}
              value={code}
              onChange={(event) => onMeta(stream.index, { language: event.target.value })}
            >
              <option value="">{copy.wizard.unnamedLang}</option>
              {extra && <option value={extra.code}>{`${extra[nameKey]} (${extra.code})`}</option>}
              {languages.map((item) => (
                <option key={item.code} value={item.code}>{`${item[nameKey]} (${item.code})`}</option>
              ))}
            </select>
          </td>
          <td>
            <input
              className="track-title"
              value={effectiveTitle(stream, row)}
              placeholder={copy.wizard.unnamedTitle}
              aria-label={`${copy.wizard.trackName}: ${stream.index}`}
              autoComplete="off"
              onChange={(event) => onMeta(stream.index, { title: event.target.value })}
            />
          </td>
          <td className="choice">
            <input
              type="checkbox"
              aria-label={`${copy.wizard.diagnostic}: ${stream.index}`}
              checked={hasTrack(diagnostic, role, stream.index)}
              onChange={() => onToggle("diagnostic", stream.index)}
            />
          </td>
          <td className="choice">
            <input
              type="checkbox"
              aria-label={`${copy.wizard.finalFile}: ${stream.index}`}
              checked={hasTrack(output, role, stream.index)}
              onChange={() => onToggle("output", stream.index)}
            />
          </td>
        </tr>;
      })}
    </tbody>
  </table>;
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
