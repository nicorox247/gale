import type { Packet } from "../api";

// Zambretti's 26 categories (A..Z), bucketed into the four status levels so
// the badge/color always carries a reserved status meaning, never a made-up
// 5th hue. The letter itself is produced by lib/core/src/wx/zambretti.hpp;
// grouping into quartiles here is just for the dashboard's status coloring.
type Status = "good" | "warning" | "serious" | "critical";

function statusFor(letter: string): Status {
  const index = letter.toUpperCase().charCodeAt(0) - "A".charCodeAt(0);
  if (index < 6) return "good"; // A-F: settled / fine
  if (index < 13) return "warning"; // G-M: fairly fine / changeable
  if (index < 20) return "serious"; // N-T: showery / unsettled
  return "critical"; // U-Z: rain / stormy
}

const STATUS_LABEL: Record<Status, string> = {
  good: "Settled",
  warning: "Changeable",
  serious: "Unsettled",
  critical: "Stormy",
};

interface Parsed {
  letter: string;
  text: string;
  status: Status;
}

// Mirrors lib/core/src/wx/zambretti.hpp's kText, in the same A..Z order.
// Kept in sync by hand: the board, not the dashboard, is the source of
// truth for the actual forecast text it sends.
const LEGEND: { letter: string; text: string; status: Status }[] = [
  "Settled fine",
  "Fine weather",
  "Becoming fine",
  "Fine, becoming less settled",
  "Fine, possible showers",
  "Fairly fine, improving",
  "Fairly fine, possible showers early",
  "Fairly fine, showery later",
  "Showery early, improving",
  "Changeable, mending",
  "Fairly fine, showers likely",
  "Rather unsettled clearing later",
  "Unsettled, probably improving",
  "Showery, bright intervals",
  "Showery, becoming less settled",
  "Changeable, some rain",
  "Unsettled, short fine intervals",
  "Unsettled, rain later",
  "Unsettled, some rain",
  "Mostly very unsettled",
  "Occasional rain, worsening",
  "Rain at times, very unsettled",
  "Rain at frequent intervals",
  "Rain, very unsettled",
  "Stormy, may improve",
  "Stormy, much rain",
].map((text, i) => {
  const letter = String.fromCharCode("A".charCodeAt(0) + i);
  return { letter, text, status: statusFor(letter) };
});

function parse(zambretti: string): Parsed {
  const sep = zambretti.indexOf(": ");
  const letter = sep > 0 ? zambretti.slice(0, sep) : zambretti;
  const text = sep > 0 ? zambretti.slice(sep + 2) : "";
  return { letter, text, status: statusFor(letter) };
}

function Legend({ currentLetter }: { currentLetter?: string }) {
  return (
    <details className="forecast-legend">
      <summary>Zambretti legend (A-Z)</summary>
      <table className="legend-table">
        <thead>
          <tr>
            <th>Letter</th>
            <th>Forecast</th>
            <th>Category</th>
          </tr>
        </thead>
        <tbody>
          {LEGEND.map((row) => (
            <tr key={row.letter} className={row.letter === currentLetter ? "legend-row-current" : undefined}>
              <td>{row.letter}</td>
              <td>{row.text}</td>
              <td>
                <span className={`forecast-dot status-${row.status}-bg`} aria-hidden="true" />{" "}
                {STATUS_LABEL[row.status]}
              </td>
            </tr>
          ))}
        </tbody>
      </table>
    </details>
  );
}

export function ForecastCard({ packets }: { packets: Packet[] }) {
  const withForecast = packets.filter(
    (p): p is Packet & { zambretti: string } => typeof p.zambretti === "string"
  );

  if (withForecast.length === 0) {
    return (
      <div className="forecast-card">
        <p className="metric-empty">
          Waiting (needs 3 h of continuous pressure history and a synced clock — see the board's own{" "}
          <code>zambretti: waiting</code> log line).
        </p>
        <Legend />
      </div>
    );
  }

  const latestPacket = withForecast[withForecast.length - 1];
  const latest = parse(latestPacket.zambretti);

  // Only the points where the forecast actually changed, most recent first.
  const changes: { at: string; parsed: Parsed }[] = [];
  let last: string | null = null;
  for (const p of withForecast) {
    if (p.zambretti === last) continue;
    last = p.zambretti;
    changes.push({ at: p.received_at, parsed: parse(p.zambretti) });
  }
  changes.reverse();

  return (
    <div className="forecast-card">
      <div className="forecast-head">
        <span className={`forecast-badge status-${latest.status}-bg`} aria-hidden="true">
          {latest.letter}
        </span>
        <div>
          <div className="forecast-category">{STATUS_LABEL[latest.status]}</div>
          <div className="forecast-title">{latest.text}</div>
        </div>
      </div>
      <div className="forecast-meta">
        As of {new Date(latestPacket.received_at).toLocaleTimeString()} · sea-level pressure trend over the last 3 h
        (see the Pressure chart)
      </div>

      {changes.length > 1 && (
        <div className="forecast-history">
          <h3>Recent changes</h3>
          {changes.slice(0, 8).map((c, i) => (
            <div className="forecast-history-row" key={i}>
              <span className={`forecast-dot status-${c.parsed.status}-bg`} aria-hidden="true" />
              <span className="forecast-history-time">{new Date(c.at).toLocaleTimeString()}</span>
              <span>
                {c.parsed.letter}: {c.parsed.text}
              </span>
            </div>
          ))}
        </div>
      )}

      <Legend currentLetter={latest.letter} />
    </div>
  );
}
