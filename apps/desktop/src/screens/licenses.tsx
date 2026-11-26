import { t } from "../i18n";
import { useApp } from "../state";

const VENDORED = [
  ["FFmpeg", "LGPL/GPL", "17de9f85972c89b5dd81378bea7b80b67b3af7f0"],
  ["MKVToolNix", "GPL-2.0", "749dea4c263627af8a9768d8af2a7d5718983c54"],
  ["libEBML", "LGPL-2.1", "3c0b5b827f237fc6a816b0dace2f56d746f502ff"],
  ["libMatroska", "LGPL-2.1", "05422799359d13347352c51e937c4aa96a78bc9c"],
  ["fmt", "MIT", "407c905e45ad75fc29bf0f9bb7c5c2fd3475976f"],
  ["OpenCV 5.1.0", "Apache-2.0", "e4f78fbcf1a773fbed69e14500e8b734963eb585"],
  ["zlib-ng 2.3.3", "zlib", "12731092979c6d07f42da27da673a9f6c7b13586"],
];

const RUNTIME = [
  ["Tauri 2", "MIT / Apache-2.0"],
  ["React 19", "MIT"],
  ["WebView2", "Microsoft software license"],
];

export function Licenses() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  return <div className="stack">
    <p>{copy.licenses.intro}</p>
    <section className="panel">
      <h2>{copy.licenses.product}</h2>
      <p>AudioSwitch · GPL-2.0-or-later · 0.1.0</p>
    </section>
    <section className="panel">
      <h2>{copy.licenses.components}</h2>
      <table>
        <thead><tr><th>Componente</th><th>Licença</th><th>Revisão</th></tr></thead>
        <tbody>{VENDORED.map(([name, license, rev]) => <tr key={name}><td>{name}</td><td>{license}</td><td className="path">{rev}</td></tr>)}</tbody>
      </table>
    </section>
    <section className="panel">
      <h2>{copy.licenses.runtime}</h2>
      <table>
        <thead><tr><th>Componente</th><th>Licença</th></tr></thead>
        <tbody>{RUNTIME.map(([name, license]) => <tr key={name}><td>{name}</td><td>{license}</td></tr>)}</tbody>
      </table>
    </section>
    <p className="muted">{copy.licenses.consult}</p>
  </div>;
}
