import { getCurrentWebview } from "@tauri-apps/api/webview";
import { useEffect } from "react";
import { createRoot } from "react-dom/client";
import { ingestDropped } from "./drops";
import { isTauri } from "./engine";
import { t } from "./i18n";
import { Diagnostics } from "./screens/diagnostics";
import { History } from "./screens/history";
import { Licenses } from "./screens/licenses";
import { NewJob } from "./screens/new-job";
import { Projects } from "./screens/projects";
import { Queue } from "./screens/queue";
import { Settings } from "./screens/settings";
import { ErrorBoundary } from "./error-boundary";
import { installClientLogging, logEvent } from "./log";
import { AppProvider, useApp } from "./state";
import { fileName, type Screen } from "./types";
import { Notice } from "./widgets";
import "./style.css";

const NAV: Screen[] = ["new", "queue", "projects", "history", "diagnostics", "settings", "licenses"];

function Welcome() {
  const app = useApp();
  return <main className="welcome">
    <h1>AudioSwitch</h1>
    <h2>Idioma / Language</h2>
    <div className="actions">
      <button type="button" onClick={() => app.setLocale("pt")}>Português</button>
      <button type="button" onClick={() => app.setLocale("en")}>English</button>
    </div>
  </main>;
}

function AssignDialog() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  if (!app.assign?.length) return null;
  const path = app.assign[0];
  return <div className="modal" role="dialog" aria-modal="true" aria-labelledby="assign-title">
    <div className="panel">
      <h2 id="assign-title">{copy.wizard.assignTitle}</h2>
      <p>{copy.wizard.assignBody}</p>
      <p className="path">{path}</p>
      <div className="actions">
        <button type="button" className="primary" onClick={() => app.applyAssign({ path, asRef: true })}>{copy.wizard.asRef}</button>
        <button type="button" className="primary" onClick={() => app.applyAssign({ path, asForeign: true })}>{copy.wizard.asForeign}</button>
        <button type="button" onClick={() => {
          const rest = app.assign!.slice(1);
          app.setAssign(rest.length ? rest : null);
        }}>{copy.wizard.ignore}</button>
      </div>
    </div>
  </div>;
}

function Shell() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  const titles: Record<Screen, string> = {
    new: copy.nav.new,
    queue: copy.nav.queue,
    projects: copy.nav.projects,
    history: copy.nav.history,
    diagnostics: copy.nav.diagnostics,
    settings: copy.nav.settings,
    licenses: copy.nav.licenses,
  };

  useEffect(() => {
    function onDragOver(event: DragEvent) { event.preventDefault(); }
    function onDrop(event: DragEvent) {
      event.preventDefault();
      const files = Array.from(event.dataTransfer?.files ?? []).map((file) => {
        const extra = file as File & { path?: string };
        return extra.path || file.name;
      });
      if (!files.length) return;
      app.setScreen("new");
      app.setStep("files");
      ingestDropped(files);
    }
    window.addEventListener("dragover", onDragOver);
    window.addEventListener("drop", onDrop);
    if (!isTauri()) {
      return () => {
        window.removeEventListener("dragover", onDragOver);
        window.removeEventListener("drop", onDrop);
      };
    }
    let active = true;
    const subscription = getCurrentWebview().onDragDropEvent(({ payload }) => {
      if (!active || payload.type !== "drop") return;
      logEvent("INFO", "ui", "webview.drop", "WebView2 drop received", { count: payload.paths.length });
      app.setScreen("new");
      app.setStep("files");
      ingestDropped(payload.paths);
    });
    return () => {
      active = false;
      window.removeEventListener("dragover", onDragOver);
      window.removeEventListener("drop", onDrop);
      void subscription.then((unlisten) => unlisten(), () => undefined);
    };
  }, [app.setScreen, app.setStep]);

  return <div className="shell">
    <aside>
      <strong>{copy.app}</strong>
      <nav aria-label="AudioSwitch">
        {NAV.map((id) => <button key={id} type="button" onClick={() => app.setScreen(id)} aria-current={app.screen === id ? "page" : undefined}>{titles[id]}</button>)}
      </nav>
      <div className="aside-foot">
        <div className="actions">
          <button type="button" aria-pressed={app.mode === "simple"} onClick={() => app.setMode("simple")}>{copy.mode.simple}</button>
          <button type="button" aria-pressed={app.mode === "pro"} onClick={() => app.setMode("pro")}>{copy.mode.pro}</button>
        </div>
        {fileName(app.config.ref) && <p className="muted path">{fileName(app.config.ref)}</p>}
      </div>
    </aside>
    <main>
      <h1>{titles[app.screen]}</h1>
      <div aria-live="polite" className="live">
        {app.notice && <Notice kind={app.notice.kind} text={app.notice.text} locale={app.locale ?? "pt"} />}
      </div>
      {app.screen === "new" && <NewJob />}
      {app.screen === "queue" && <Queue />}
      {app.screen === "projects" && <Projects />}
      {app.screen === "history" && <History />}
      {app.screen === "diagnostics" && <Diagnostics />}
      {app.screen === "settings" && <Settings />}
      {app.screen === "licenses" && <Licenses />}
    </main>
    <AssignDialog />
  </div>;
}

function Root() {
  const app = useApp();
  if (!app.locale) return <Welcome />;
  return <Shell />;
}

installClientLogging();
createRoot(document.getElementById("root")!).render(<ErrorBoundary><AppProvider><Root /></AppProvider></ErrorBoundary>);
