import inventory from "../inventory.json";
import { t } from "../i18n";
import { useApp } from "../state";

export function Licenses() {
  const app = useApp();
  const copy = t(app.locale ?? "pt");
  return <div className="stack">
    <p>{copy.licenses.intro}</p>
    <section className="panel">
      <h2>{copy.licenses.product}</h2>
      <p>{inventory.product.name} · {inventory.product.license} · {inventory.product.version}</p>
    </section>
    <section className="panel">
      <h2>{copy.licenses.components}</h2>
      <table>
        <thead>
          <tr>
            <th>{copy.licenses.component}</th>
            <th>{copy.licenses.license}</th>
            <th>{copy.licenses.revision}</th>
            <th>{copy.licenses.presence}</th>
          </tr>
        </thead>
        <tbody>{inventory.vendored.map((item) => <tr key={item.name}>
          <td>{item.name}</td>
          <td>{item.license}</td>
          <td className="path">{item.revision}</td>
          <td>{item.inBinary ? copy.licenses.inBinary : copy.licenses.sourceOnly}</td>
        </tr>)}</tbody>
      </table>
    </section>
    <section className="panel">
      <h2>{copy.licenses.runtime}</h2>
      <table>
        <thead>
          <tr>
            <th>{copy.licenses.component}</th>
            <th>{copy.licenses.license}</th>
          </tr>
        </thead>
        <tbody>{inventory.runtime.map((item) => <tr key={item.name}>
          <td>{item.name}</td>
          <td>{item.license}</td>
        </tr>)}</tbody>
      </table>
    </section>
    <p className="muted">{copy.licenses.consult}</p>
  </div>;
}
