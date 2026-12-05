import type { Health } from "../api";

export function StatusBanner({ health }: { health: Health | null }) {
  if (!health) {
    return (
      <div className="status-banner status-unknown">
        <span className="status-dot" />
        <span>Waiting for the receiver…</span>
      </div>
    );
  }

  const cls = health.online ? "status-good" : "status-critical";
  const label = health.online ? "Online" : "Offline";

  return (
    <div className={`status-banner ${cls}`}>
      <span className="status-dot" aria-hidden="true" />
      <span className="status-label">{label}</span>
      {health.reason && <span className="status-reason">{health.reason}</span>}
      <span className="status-sep" />
      <span>Device: {health.device ?? "—"}</span>
      <span className="status-sep" />
      <span>Firmware: {health.firmware ?? "—"}</span>
      <span className="status-sep" />
      <span>Seq: {health.seq ?? "—"}</span>
      <span className="status-sep" />
      <span>
        Gaps (last {health.packets_in_history ?? 0}): {health.gaps_in_history ?? 0}
      </span>
      <span className="status-sep" />
      <span>
        Last seen: {health.last_seen ? new Date(health.last_seen).toLocaleTimeString() : "never"}
      </span>
    </div>
  );
}
