import { useEffect, useState } from "react";
import "./App.css";
import { fetchHealth, fetchHistory, type Health, type Packet } from "./api";
import { ForecastCard } from "./components/ForecastCard";
import { MetricChart, type MetricPoint } from "./components/MetricChart";
import { StatusBanner } from "./components/StatusBanner";

type Tab = "readings" | "forecast";

const POLL_MS = 5000;

function toPoints(packets: Packet[], key: keyof Packet): MetricPoint[] {
  return packets
    .filter((p) => p.ok && typeof p[key] === "number")
    .map((p) => ({ t: new Date(p.received_at), value: p[key] as number }));
}

export default function App() {
  const [health, setHealth] = useState<Health | null>(null);
  const [packets, setPackets] = useState<Packet[]>([]);
  const [error, setError] = useState<string | null>(null);
  const [tab, setTab] = useState<Tab>("readings");

  useEffect(() => {
    let cancelled = false;

    async function poll() {
      try {
        const [h, hist] = await Promise.all([fetchHealth(), fetchHistory(200)]);
        if (cancelled) return;
        setHealth(h);
        setPackets(hist);
        setError(null);
      } catch (e) {
        if (!cancelled) setError(e instanceof Error ? e.message : String(e));
      }
    }

    poll();
    const id = setInterval(poll, POLL_MS);
    return () => {
      cancelled = true;
      clearInterval(id);
    };
  }, []);

  return (
    <div className="app">
      <header className="app-header">
        <h1>wx-nowcaster</h1>
        <p className="app-subtitle">Live readings and device health</p>
      </header>

      {error && <div className="status-banner status-critical">Can't reach the receiver: {error}</div>}

      <StatusBanner health={health} />

      <div className="tab-row">
        <button
          className={`tab-button ${tab === "readings" ? "active" : ""}`}
          onClick={() => setTab("readings")}
        >
          Live readings
        </button>
        <button
          className={`tab-button ${tab === "forecast" ? "active" : ""}`}
          onClick={() => setTab("forecast")}
        >
          Forecast
        </button>
      </div>

      {tab === "readings" ? (
        <div className="metric-grid">
          <MetricChart title="Temperature" unit="°C" color="var(--series-1)" points={toPoints(packets, "temp_c")} />
          <MetricChart title="Humidity" unit="%" color="var(--series-3)" points={toPoints(packets, "rh_pct")} />
          <MetricChart
            title="Pressure"
            unit=" hPa"
            color="var(--series-1)"
            decimals={2}
            points={toPoints(packets, "p_hpa")}
          />
          <MetricChart
            title="Gas resistance"
            unit=" kΩ"
            color="var(--series-3)"
            points={toPoints(packets, "gas_kohm")}
          />
        </div>
      ) : (
        <ForecastCard packets={packets} />
      )}
    </div>
  );
}
