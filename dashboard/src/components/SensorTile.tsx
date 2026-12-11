// One sensor: the current value, a line chart of the window ending at the
// newest reading, and how much it changed over that window.
import { useState } from "react";
import { formatHour, formatSpan, formatTime } from "../format";

export interface Point {
  t: number; // ms since the epoch
  value: number;
}

interface Props {
  label: string;
  points: Point[]; // oldest first, already in the display unit
  unit: string;
  decimals: number;
  color: string; // the line's color, a CSS value
  note?: string; // a line under the title, e.g. the reading in °C
}

export function SensorTile({ label, points, unit, decimals, color, note }: Props) {
  const first = points[0];
  const latest = points.at(-1);

  // Judge the direction on the rounded change, so "▼ 0" can't happen.
  const change = latest ? latest.value - first.value : 0;
  const shown = Math.abs(change).toFixed(decimals);
  const span = latest ? formatSpan(latest.t - first.t) : "";
  const summary =
    Number(shown) === 0 ? `Unchanged in ${span}` : `${change > 0 ? "▲" : "▼"} ${shown} ${unit} in ${span}`;

  return (
    <section className="card">
      <div className="card-head">
        <h2 className="card-title">{label}</h2>
        {latest && (
          <span className="card-value">
            {latest.value.toFixed(decimals)}
            <span className="unit">{unit}</span>
          </span>
        )}
      </div>
      <div className="card-note">{note}</div>
      {latest ? (
        <>
          <Chart points={points} decimals={decimals} unit={unit} color={color} />
          <div className="card-foot">
            <strong>{summary}</strong>
            <span>{formatTime(new Date(latest.t))}</span>
          </div>
        </>
      ) : (
        <p className="waiting">No readings yet</p>
      )}
    </section>
  );
}

// Longer than this between two readings (normally 1 min apart) is a gap:
// the line breaks there instead of drawing a trend nobody measured.
const GAP_MS = 5 * 60 * 1000;

const HOUR_MS = 60 * 60 * 1000;

// Everything is placed in percent of the plot box, so the chart fills
// whatever space the grid gives it without measuring the DOM. The SVG is
// stretched to the box, and non-scaling-stroke keeps its lines 2px; the
// labels, dots and tooltip are HTML on top, so they don't stretch.
function Chart({ points, decimals, unit, color }: { points: Point[]; decimals: number; unit: string; color: string }) {
  // The reading under the cursor, or null when the cursor is elsewhere.
  const [hover, setHover] = useState<Point | null>(null);

  const t0 = points[0].t;
  const latest = points.at(-1)!;
  const tSpan = latest.t - t0 || 1;
  const values = points.map((p) => p.value);
  const low = Math.min(...values);
  const high = Math.max(...values);
  const vSpan = high - low || 1;

  const x = (t: number) => ((t - t0) / tSpan) * 100;
  const y = (v: number) => 10 + (1 - (v - low) / vSpan) * 80; // 10% headroom top and bottom

  const path = points
    .map((p, i) => {
      const startsSegment = i === 0 || p.t - points[i - 1].t > GAP_MS;
      return `${startsSegment ? "M" : "L"}${x(p.t).toFixed(2)},${y(p.value).toFixed(2)}`;
    })
    .join(" ");

  // High, middle and low of the window; one line if the value never moved.
  const gridValues = high === low ? [high] : [high, (high + low) / 2, low];

  // A tick on every hour in the window. New York's offset from UTC is a whole
  // number of hours, so rounding up in UTC lands on a local hour too.
  const hours: number[] = [];
  for (let t = Math.ceil(t0 / HOUR_MS) * HOUR_MS; t <= latest.t; t += HOUR_MS) hours.push(t);

  // Map the cursor's x to a time, then snap to the reading closest to it.
  function onPointerMove(e: React.PointerEvent<HTMLDivElement>) {
    const box = e.currentTarget.getBoundingClientRect();
    const t = t0 + ((e.clientX - box.left) / box.width) * tSpan;
    let nearest = points[0];
    for (const p of points) if (Math.abs(p.t - t) < Math.abs(nearest.t - t)) nearest = p;
    setHover(nearest);
  }

  return (
    <div className="chart">
      <div className="y-axis" aria-hidden="true">
        {gridValues.map((v, i) => (
          <span key={i} style={{ top: `${y(v)}%` }}>
            {v.toFixed(decimals)}
          </span>
        ))}
      </div>
      <div className="plot" onPointerMove={onPointerMove} onPointerLeave={() => setHover(null)}>
        <svg viewBox="0 0 100 100" preserveAspectRatio="none" aria-hidden="true">
          {gridValues.map((v, i) => (
            <line key={i} className="grid-line" x1="0" x2="100" y1={y(v)} y2={y(v)} vectorEffect="non-scaling-stroke" />
          ))}
          {hours.map((t) => (
            <line key={t} className="grid-line" x1={x(t)} x2={x(t)} y1="0" y2="100" vectorEffect="non-scaling-stroke" />
          ))}
          <path className="line" d={path} stroke={color} vectorEffect="non-scaling-stroke" />
        </svg>
        <span className="dot" style={{ left: `${x(latest.t)}%`, top: `${y(latest.value)}%`, background: color }} />
        {hover && <HoverMarker point={hover} left={x(hover.t)} top={y(hover.value)} {...{ decimals, unit, color }} />}
      </div>
      <div className="x-axis" aria-hidden="true">
        {hours.map((t) => (
          <span key={t} style={{ left: `${x(t)}%` }}>
            {formatHour(new Date(t))}
          </span>
        ))}
      </div>
    </div>
  );
}

interface MarkerProps {
  point: Point;
  left: number; // percent of the plot's width
  top: number; // percent of the plot's height
  decimals: number;
  unit: string;
  color: string;
}

// A vertical line through the hovered reading, a dot on it, and a label with
// its value and time. Near an edge the label shifts inward so it stays in the card.
function HoverMarker({ point, left, top, decimals, unit, color }: MarkerProps) {
  const align = left < 15 ? "start" : left > 85 ? "end" : "center";
  return (
    <>
      <span className="crosshair" style={{ left: `${left}%` }} />
      <span className="dot" style={{ left: `${left}%`, top: `${top}%`, background: color }} />
      <span className={`tooltip tooltip-${align}`} style={{ left: `${left}%` }}>
        <strong>
          {point.value.toFixed(decimals)} {unit}
        </strong>{" "}
        {formatTime(new Date(point.t))}
      </span>
    </>
  );
}
