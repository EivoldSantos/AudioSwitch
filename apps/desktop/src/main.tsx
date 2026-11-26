import { invoke } from "@tauri-apps/api/core";
import { getCurrentWebview } from "@tauri-apps/api/webview";
import { open } from "@tauri-apps/plugin-dialog";
import { useEffect, useRef, useState } from "react";
import { createRoot } from "react-dom/client";
import "./style.css";

type Locale = "pt" | "en";
type Stream = { index: number; type: string; codec: string; language: string | null; title: string | null };
type ProbeResult =
  | { schemaVersion: 1; ok: true; durationSeconds: number | null; format: string; chapterCount: number; streams: Stream[] }
  | { schemaVersion: 1; ok: false; error: { code: string; message: string } };
const labels = {
  pt: { inspect: "Inspecionar mídia", preferences: "Configurações", input: "Arquivo de mídia", choose: "Selecionar arquivo", drop: "ou arraste um arquivo para a janela", working: "Lendo arquivo…", format: "Formato", duration: "Duração", chapters: "Capítulos", index: "Faixa", type: "Tipo", language: "Idioma", title: "Nome" },
  en: { inspect: "Inspect media", preferences: "Settings", input: "Media file", choose: "Choose file", drop: "or drop a file into the window", working: "Reading file…", format: "Format", duration: "Duration", chapters: "Chapters", index: "Track", type: "Type", language: "Language", title: "Name" },
};

function App() {
  const [locale, setLocale] = useState<Locale | null>(() => {
    const saved = localStorage.getItem("locale");
    return saved === "pt" || saved === "en" ? saved : null;
  });
  const [settings, setSettings] = useState(false);
  const [path, setPath] = useState("");
  const [busy, setBusy] = useState(false);
  const [error, setError] = useState("");
  const [result, setResult] = useState<Extract<ProbeResult, { ok: true }> | null>(null);
  const request = useRef(0);
  const t = labels[locale ?? "pt"];

  function changeLocale(value: Locale) {
    localStorage.setItem("locale", value);
    document.documentElement.lang = value === "pt" ? "pt-BR" : "en";
    setLocale(value);
  }

  async function inspect(file: string) {
    const serial = ++request.current;
    setPath(file);
    setResult(null);
    setError("");
    setBusy(true);
    try {
      const response = await invoke<ProbeResult>("probe_media", { path: file });
      if (serial !== request.current) return;
      if (response.ok) setResult(response);
      else setError(response.error.message);
    } catch (cause) {
      if (serial === request.current) setError(String(cause));
    } finally {
      if (serial === request.current) setBusy(false);
    }
  }

  useEffect(() => {
    if (!locale) return;
    document.documentElement.lang = locale === "pt" ? "pt-BR" : "en";
    let active = true;
    const subscription = getCurrentWebview().onDragDropEvent(({ payload }) => {
      if (active && payload.type === "drop" && payload.paths[0]) {
        setSettings(false);
        void inspect(payload.paths[0]);
      }
    });
    void subscription.catch((cause) => { if (active) setError(String(cause)); });
    return () => {
      active = false;
      void subscription.then((unlisten) => unlisten(), () => undefined);
    };
  }, [locale]);

  async function choose() {
    try {
      const file = await open({ multiple: false, directory: false });
      if (typeof file === "string") await inspect(file);
    } catch (cause) {
      setError(String(cause));
    }
  }

  const languages = <div className="actions">
    <button onClick={() => changeLocale("pt")} aria-pressed={locale === "pt"}>Português</button>
    <button onClick={() => changeLocale("en")} aria-pressed={locale === "en"}>English</button>
  </div>;

  if (!locale) return <main className="welcome"><h1>AudioSwitch</h1><h2>Idioma / Language</h2>{languages}</main>;
  return <div className="shell">
    <aside>
      <strong>AudioSwitch</strong>
      <nav aria-label="AudioSwitch">
        <button onClick={() => setSettings(false)} aria-current={!settings ? "page" : undefined}>{t.inspect}</button>
        <button onClick={() => setSettings(true)} aria-current={settings ? "page" : undefined}>{t.preferences}</button>
      </nav>
    </aside>
    <main>
      <h1>{settings ? t.preferences : t.inspect}</h1>
      {settings ? <section className="panel"><h2>{t.language}</h2>{languages}</section> : <>
        <section className="panel drop">
          <h2>{t.input}</h2>
          <button className="primary" onClick={() => void choose()}>{t.choose}</button>
          <p>{t.drop}</p>
          {path && <p className="path">{path}</p>}
        </section>
        {busy && <p role="status">{t.working}</p>}
        {error && <p className="error" role="alert">{error}</p>}
        {result && <section className="panel results">
          <dl>
            <div><dt>{t.format}</dt><dd>{result.format}</dd></div>
            <div><dt>{t.duration}</dt><dd>{result.durationSeconds === null ? "—" : `${new Intl.NumberFormat(locale, { maximumFractionDigits: 2 }).format(result.durationSeconds)} s`}</dd></div>
            <div><dt>{t.chapters}</dt><dd>{result.chapterCount}</dd></div>
          </dl>
          <table>
            <thead><tr><th>{t.index}</th><th>{t.type}</th><th>Codec</th><th>{t.language}</th><th>{t.title}</th></tr></thead>
            <tbody>{result.streams.map((stream) => <tr key={stream.index}><td>{stream.index}</td><td>{stream.type}</td><td>{stream.codec}</td><td>{stream.language ?? "—"}</td><td>{stream.title ?? "—"}</td></tr>)}</tbody>
          </table>
        </section>}
      </>}
    </main>
  </div>;
}

createRoot(document.getElementById("root")!).render(<App />);
