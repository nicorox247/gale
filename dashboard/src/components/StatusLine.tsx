// One line at the bottom: is the board online, and when did it last report.
import type { Health } from "../api";
import { formatTime } from "../format";

export function StatusLine({ health, error }: { health: Health | null; error: string | null }) {
  if (error) return <footer className="status status-critical">Can't reach the receiver: {error}</footer>;
  if (!health) return <footer className="status">Connecting…</footer>;

  const lastSeen = health.last_seen ? formatTime(new Date(health.last_seen)) : "never";

  return (
    <footer className={`status ${health.online ? "status-good" : "status-critical"}`}>
      <span className="status-state">
        <span className="status-dot" aria-hidden="true" />
        <strong>{health.online ? "Online" : "Offline"}</strong>
      </span>
      <span>Last reading {lastSeen}</span>
      <span>Reading #{health.seq ?? "—"}</span>
      <span>
        {health.gaps_in_history ?? 0} missed in the last {health.packets_in_history ?? 0}
      </span>
      <span>Firmware {health.firmware ?? "—"}</span>
    </footer>
  );
}
