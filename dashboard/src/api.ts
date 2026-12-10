// Talks to server/receiver.py. Point VITE_API_BASE at wherever that's
// running (see .env.example) — a laptop on your bench now, a public host
// later, no code changes either way.
// s
const API_BASE = import.meta.env.VITE_API_BASE ?? "http://localhost:8000";

export interface MlpForecast {
  rain_prob: number;
  temp_6h_c: number;
  p_6h_hpa: number;
}

export interface Packet {
  device?: string;
  fw?: string;
  seq?: number;
  t?: number;
  uptime_ms?: number;
  ok?: boolean;
  temp_c?: number;
  rh_pct?: number;
  p_hpa?: number;
  gas_kohm?: number;
  error?: string;
  // "<letter>: <text>", e.g. "O: Showery, becoming less settled". Null until
  // the board has 3 h of history and a synced clock (see zambretti.hpp).
  zambretti?: string | null;
  // 6-hour MLP-32 forecast from lib/core/src/wx/mlp.hpp. Null until 6 h of
  // history and a synced clock. Schema source of truth: docs/telemetry-schema.json.
  forecast?: MlpForecast | null;
  received_at: string;
}

export interface Health {
  online: boolean;
  reason: string | null;
  last_seen: string | null;
  seq?: number;
  firmware?: string;
  device?: string;
  ok?: boolean;
  gaps_in_history?: number;
  packets_in_history?: number;
}

async function getJson<T>(path: string): Promise<T> {
  const res = await fetch(`${API_BASE}${path}`);
  if (!res.ok) throw new Error(`${path} -> HTTP ${res.status}`);
  return res.json() as Promise<T>;
}

export const fetchHealth = () => getJson<Health>("/health");

export const fetchHistory = (limit = 200) =>
  getJson<{ count: number; packets: Packet[] }>(`/history?limit=${limit}`).then((r) => r.packets);
