import { pickFile, pickSave, readTextFile, writeTextFile } from "../engine";
import { t } from "../i18n";
import { useApp } from "../state";
import { defaultConfig, fileName, type JobConfig } from "../types";

function isConfig(value: unknown): value is JobConfig {
  if (!value || typeof value !== "object") return false;
  const object = value as JobConfig;
  return object.schemaVersion === 1 && typeof object.ref === "string";
}

export function Projects() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");

  async function importJson() {
    const path = await pickFile([{ name: "JSON", extensions: ["json"] }]);
    if (!path) return;
    try {
      const parsed = JSON.parse(await readTextFile(path));
      const config = parsed.config ?? parsed;
      if (!isConfig(config)) {
        app.say({ kind: "error", text: copy.projects.invalid });
        return;
      }
      app.importProject({ ...defaultConfig(), ...config, schemaVersion: 1 }, fileName(path));
      app.say({ kind: "info", text: copy.projects.imported });
    } catch {
      app.say({ kind: "error", text: copy.projects.invalid });
    }
  }

  async function exportJson(id: string) {
    const item = app.projects.find((project) => project.id === id);
    if (!item) return;
    const path = await pickSave(`${item.name}.json`);
    if (!path) return;
    await writeTextFile(path, JSON.stringify({ schemaVersion: 1, name: item.name, config: item.config }, null, 2));
  }

  return <div>
    <div className="actions">
      <button type="button" className="primary" onClick={() => app.saveProject()}>{copy.projects.create}</button>
      <button type="button" onClick={() => void importJson()}>{copy.projects.import}</button>
    </div>
    {app.projects.length === 0 && <section className="panel empty"><p>{copy.projects.empty}</p></section>}
    {app.projects.length > 0 && <table>
      <thead><tr><th>{copy.common.name}</th><th>{copy.common.path}</th><th>{copy.common.actions}</th></tr></thead>
      <tbody>
        {app.projects.map((item) => <tr key={item.id}>
          <td>{item.name}</td>
          <td className="path">{item.config.ref || item.config.refDir || copy.common.empty}</td>
          <td className="row wrap">
            <button type="button" onClick={() => app.openProject(item.id)}>{copy.projects.open}</button>
            <button type="button" onClick={() => void exportJson(item.id)}>{copy.projects.export}</button>
            <button type="button" onClick={() => app.forgetProject(item.id)}>{copy.projects.remove}</button>
          </td>
        </tr>)}
      </tbody>
    </table>}
  </div>;
}
