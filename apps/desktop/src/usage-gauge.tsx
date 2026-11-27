function polar(cx: number, cy: number, radius: number, angle: number) {
  return { x: cx + radius * Math.cos(angle), y: cy - radius * Math.sin(angle) };
}

function arc(cx: number, cy: number, radius: number, from: number, to: number) {
  const start = polar(cx, cy, radius, from);
  const end = polar(cx, cy, radius, to);
  const large = to - from > Math.PI ? 1 : 0;
  return `M ${start.x.toFixed(2)} ${start.y.toFixed(2)} A ${radius} ${radius} 0 ${large} 1 ${end.x.toFixed(2)} ${end.y.toFixed(2)}`;
}

function tone(value: number) {
  if (value >= 80) return { stroke: "#e85d4c", fill: "#3a1b22", text: "#ffb6c3" };
  if (value >= 50) return { stroke: "#f5c242", fill: "#3a2d14", text: "#ffd18a" };
  return { stroke: "#3ecf8e", fill: "#163226", text: "#9aefc4" };
}

export function UsageGauge({
  label,
  value,
  hint,
}: {
  label: string;
  value: number;
  hint?: string;
}) {
  const pct = Math.max(0, Math.min(100, value));
  const cx = 60;
  const cy = 58;
  const radius = 44;
  const start = Math.PI;
  const span = Math.PI;
  const angle = start - (pct / 100) * span;
  const needle = polar(cx, cy, radius - 6, angle);
  const marks = [0, 25, 50, 75, 100];
  const colors = tone(pct);
  const ticks = marks.map((mark) => {
    const a = start - (mark / 100) * span;
    const outer = polar(cx, cy, radius + 2, a);
    const inner = polar(cx, cy, radius - 7, a);
    const labelPos = polar(cx, cy, radius + 12, a);
    return { mark, outer, inner, labelPos };
  });
  return <figure className="usage-gauge">
    <svg viewBox="0 0 120 86" aria-hidden="true">
      <path d={arc(cx, cy, radius, start, 0)} className="usage-gauge-track" />
      <path d={arc(cx, cy, radius, start, start - 0.5 * span)} className="usage-gauge-band" stroke="#3ecf8e" />
      <path d={arc(cx, cy, radius, start - 0.5 * span, start - 0.8 * span)} className="usage-gauge-band" stroke="#f5c242" />
      <path d={arc(cx, cy, radius, start - 0.8 * span, 0)} className="usage-gauge-band" stroke="#e85d4c" />
      {ticks.map((tick) => (
        <g key={tick.mark}>
          <line x1={tick.inner.x} y1={tick.inner.y} x2={tick.outer.x} y2={tick.outer.y} className="usage-gauge-tick" />
          <text x={tick.labelPos.x} y={tick.labelPos.y} className="usage-gauge-mark">{tick.mark}</text>
        </g>
      ))}
      <line x1={cx} y1={cy} x2={needle.x} y2={needle.y} className="usage-gauge-needle" />
      <circle cx={cx} cy={cy} r="4.5" className="usage-gauge-hub" />
    </svg>
    <figcaption>
      <strong title={label}>{label}</strong>
      <span className="usage-gauge-value" style={{ background: colors.fill, color: colors.text }}>{Math.round(pct)}%</span>
      {hint ? <small>{hint}</small> : null}
    </figcaption>
  </figure>;
}
