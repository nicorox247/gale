import { useMemo, useRef, useState } from "react";

export interface MetricPoint {
  t: Date;
  value: number;
}

// An alternate unit to toggle between, e.g. °F vs °C. `convert` takes the
// point's original value (whatever unit `points` is already in) and returns
// the display value for this option.
export interface UnitOption {
  label: string;
  convert: (value: number) => number;
}

interface Props {
  title: string;
  unit: string;
  color: string; // one categorical slot, fixed per metric — this is a single-series chart, so no legend box
  points: MetricPoint[];
  decimals?: number;
  // When given, a small toggle replaces the static `unit` label; `points` are
  // still passed in their original unit and converted per the active option.
  units?: UnitOption[];
  defaultUnitIndex?: number;
}

const WIDTH = 560;
const HEIGHT = 160;
const PAD = { top: 12, right: 12, bottom: 20, left: 44 };

export function MetricChart({ title, unit, color, points: rawPoints, decimals = 1, units, defaultUnitIndex = 0 }: Props) {
  const [hoverIndex, setHoverIndex] = useState<number | null>(null);
  const [showTable, setShowTable] = useState(false);
  const [unitIndex, setUnitIndex] = useState(defaultUnitIndex);
  const svgRef = useRef<SVGSVGElement>(null);

  const activeUnit = units ? units[unitIndex] : null;
  const displayUnit = activeUnit ? activeUnit.label : unit;
  const points = useMemo(
    () => (activeUnit ? rawPoints.map((p) => ({ t: p.t, value: activeUnit.convert(p.value) })) : rawPoints),
    [rawPoints, activeUnit]
  );

  const plot = useMemo(() => {
    if (points.length === 0) return null;
    const values = points.map((p) => p.value);
    const minV = Math.min(...values);
    const maxV = Math.max(...values);
    const span = maxV - minV || 1;
    const yPad = span * 0.15;
    const yMin = minV - yPad;
    const yMax = maxV + yPad;

    const innerW = WIDTH - PAD.left - PAD.right;
    const innerH = HEIGHT - PAD.top - PAD.bottom;

    const x = (i: number) => PAD.left + (points.length === 1 ? innerW / 2 : (i / (points.length - 1)) * innerW);
    const y = (v: number) => PAD.top + innerH - ((v - yMin) / (yMax - yMin)) * innerH;

    const path = points.map((p, i) => `${i === 0 ? "M" : "L"}${x(i)},${y(p.value)}`).join(" ");

    const gridLines = [0, 0.5, 1].map((f) => ({
      y: PAD.top + innerH * f,
      value: yMax - (yMax - yMin) * f,
    }));

    return { x, y, path, gridLines, innerW, innerH };
  }, [points]);

  if (!plot || points.length === 0) {
    return (
      <div className="metric-card">
        <div className="metric-head">
          <span className="metric-title">{title}</span>
        </div>
        <p className="metric-empty">No readings yet</p>
      </div>
    );
  }

  const handleMove = (e: React.PointerEvent<SVGSVGElement>) => {
    const svg = svgRef.current;
    if (!svg) return;
    const rect = svg.getBoundingClientRect();
    const px = ((e.clientX - rect.left) / rect.width) * WIDTH;
    let nearest = 0;
    let best = Infinity;
    points.forEach((_, i) => {
      const d = Math.abs(plot.x(i) - px);
      if (d < best) {
        best = d;
        nearest = i;
      }
    });
    setHoverIndex(nearest);
  };

  const latest = points[points.length - 1];
  const hovered = hoverIndex !== null ? points[hoverIndex] : latest;

  return (
    <div className="metric-card">
      <div className="metric-head">
        <span className="metric-title">{title}</span>
        <span className="metric-value" style={{ color: "var(--text-primary)" }}>
          {latest.value.toFixed(decimals)}
          <span className="metric-unit">{displayUnit}</span>
        </span>
      </div>

      {/* Always rendered, even with no units to toggle: reserves the same
          vertical space on every card so Temperature isn't taller than
          Humidity/Pressure/Gas just because it alone has buttons here. */}
      <div className="unit-toggle" role="group" aria-label={units ? `${title} unit` : undefined}>
        {units?.map((u, i) => (
          <button
            key={u.label}
            type="button"
            className={`unit-toggle-button ${i === unitIndex ? "active" : ""}`}
            aria-pressed={i === unitIndex}
            onClick={() => setUnitIndex(i)}
          >
            {u.label}
          </button>
        ))}
      </div>

      <svg
        ref={svgRef}
        className="metric-svg"
        viewBox={`0 0 ${WIDTH} ${HEIGHT}`}
        onPointerMove={handleMove}
        onPointerLeave={() => setHoverIndex(null)}
        role="img"
        aria-label={`${title} over time, latest ${latest.value.toFixed(decimals)} ${displayUnit}`}
      >
        {plot.gridLines.map((g, i) => (
          <g key={i}>
            <line x1={PAD.left} x2={WIDTH - PAD.right} y1={g.y} y2={g.y} className="grid-line" />
            <text x={PAD.left - 8} y={g.y} className="grid-label" textAnchor="end" dominantBaseline="middle">
              {g.value.toFixed(decimals)}
            </text>
          </g>
        ))}

        <path d={plot.path} fill="none" stroke={color} strokeWidth={2} strokeLinejoin="round" strokeLinecap="round" />

        {/* end marker: >=8px, 2px surface ring */}
        <circle cx={plot.x(points.length - 1)} cy={plot.y(latest.value)} r={6} fill="var(--surface-1)" />
        <circle cx={plot.x(points.length - 1)} cy={plot.y(latest.value)} r={4} fill={color} />

        {hoverIndex !== null && (
          <>
            <line
              x1={plot.x(hoverIndex)}
              x2={plot.x(hoverIndex)}
              y1={PAD.top}
              y2={PAD.top + plot.innerH}
              className="crosshair"
            />
            <circle cx={plot.x(hoverIndex)} cy={plot.y(points[hoverIndex].value)} r={6} fill="var(--surface-1)" />
            <circle cx={plot.x(hoverIndex)} cy={plot.y(points[hoverIndex].value)} r={4} fill={color} />
          </>
        )}
      </svg>

      <div className="metric-tooltip" aria-live="polite">
        <strong>{hovered.value.toFixed(decimals)}{displayUnit}</strong>
        <span>{hovered.t.toLocaleTimeString()}</span>
      </div>

      <button type="button" className="table-toggle" onClick={() => setShowTable((s) => !s)}>
        {showTable ? "Hide table" : "View as table"}
      </button>

      {showTable && (
        <table className="metric-table">
          <thead>
            <tr>
              <th>Time</th>
              <th>{title} ({displayUnit})</th>
            </tr>
          </thead>
          <tbody>
            {points.map((p, i) => (
              <tr key={i}>
                <td>{p.t.toLocaleTimeString()}</td>
                <td>{p.value.toFixed(decimals)}</td>
              </tr>
            ))}
          </tbody>
        </table>
      )}
    </div>
  );
}
