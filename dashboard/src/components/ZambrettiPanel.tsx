// The Zambretti forecast, as computed on the board (lib/core/src/wx/zambretti.hpp).
// The board sends "<letter>: <text>"; the dashboard only adds a category and color.
import { formatTime } from "../format";

type Status = "good" | "warning" | "serious" | "critical";

// The 26 letters run from settled (A) to stormy (Z). Four bands map them onto
// the reserved status colors, and each band has a label so color is never the
// only cue. The examples are real forecast texts from that band (zambretti.hpp).
const CATEGORIES = [
  { status: "good", label: "Settled", first: "A", last: "F", example: "Fine weather" },
  { status: "warning", label: "Changeable", first: "G", last: "M", example: "Changeable, mending" },
  { status: "serious", label: "Unsettled", first: "N", last: "T", example: "Unsettled, some rain" },
  { status: "critical", label: "Stormy", first: "U", last: "Z", example: "Stormy, much rain" },
] as const satisfies readonly { status: Status; label: string; first: string; last: string; example: string }[];

type Category = (typeof CATEGORIES)[number];

function categoryOf(letter: string): Category {
  const upper = letter.toUpperCase();
  return CATEGORIES.find((c) => upper <= c.last) ?? CATEGORIES[CATEGORIES.length - 1];
}

interface Props {
  zambretti: string | null;
  at: Date | null; // when the packet carrying it arrived
}

export function ZambrettiPanel({ zambretti, at }: Props) {
  if (!zambretti) {
    return (
      <section className="card">
        <Head />
        <p className="waiting">Waiting for 3 hours of history and a synced clock.</p>
      </section>
    );
  }

  const [letter, text = ""] = zambretti.split(": ", 2);
  const current = categoryOf(letter);

  return (
    <section className="card">
      <Head />
      <div className="zambretti">
        <span className={`badge status-${current.status}`}>{letter}</span>
        <div>
          <div className="stat-label">{current.label}</div>
          <div className="zambretti-text">{text}</div>
        </div>
      </div>

      <hr className="divider" />
      <table className="key">
        <tbody>
          {CATEGORIES.map((c) => (
            <tr key={c.label} className={c === current ? "key-current" : undefined}>
              <td>
                <span className={`status-dot status-${c.status}`} aria-hidden="true" /> {c.label}
              </td>
              <td>
                {c.first}–{c.last}
              </td>
              <td>{c.example}</td>
            </tr>
          ))}
        </tbody>
      </table>

      <div className="card-foot">
        <strong>26 forecasts, A (settled) to Z (stormy)</strong>
        {at && <span>{formatTime(at)}</span>}
      </div>
    </section>
  );
}

function Head() {
  return (
    <>
      <div className="card-head">
        <h2 className="card-title">Zambretti forecast</h2>
      </div>
      <div className="card-note">From the sea-level pressure and its 3-hour trend</div>
    </>
  );
}
