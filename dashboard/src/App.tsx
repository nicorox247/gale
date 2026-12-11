// The live dashboard: one screen, no scrolling, so it can be demoed hands-off.
// Polls the receiver and shows the latest reading, its trend, and both forecasts.
import { useEffect, useState } from "react";
import "./App.css";
import { fetchHealth, fetchHistory, type Health, type Packet } from "./api";
import { DigitalClock } from "./components/DigitalClock";
import { MlpPanel } from "./components/MlpPanel";
import { SensorTile, type Point } from "./components/SensorTile";
import { StatusLine } from "./components/StatusLine";
import { ZambrettiPanel } from "./components/ZambrettiPanel";
import { cToF } from "./format";

const POLL_MS = 5_000;
// The trends cover 6 h, the same window the MLP's features look at. At one
// reading a minute that is 360 packets, or fewer if the board was down.
const WINDOW_MS = 6 * 60 * 60 * 1000;
const HISTORY_PACKETS = 360;

type Measurement = "temp_c" | "rh_pct" | "p_hpa" | "gas_kohm";

// One measurement over the last WINDOW_MS, oldest first, skipping failed reads.
function series(packets: Packet[], key: Measurement, convert = (v: number) => v): Point[] {
  const newest = packets.at(-1);
  if (!newest) return [];
  const since = Date.parse(newest.received_at) - WINDOW_MS;
  return packets.flatMap((p) => {
    const t = Date.parse(p.received_at);
    const value = p[key];
    return p.ok && value !== undefined && t >= since ? [{ t, value: convert(value) }] : [];
  });
}

export default function App() {
  const [health, setHealth] = useState<Health | null>(null);
  const [packets, setPackets] = useState<Packet[]>([]);
  const [error, setError] = useState<string | null>(null);

  useEffect(() => {
    let cancelled = false;

    async function poll() {
      try {
        const [h, history] = await Promise.all([fetchHealth(), fetchHistory(HISTORY_PACKETS)]);
        if (cancelled) return;
        setHealth(h);
        setPackets(history);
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

  // Forecasts come from the newest packet only: if the board stops sending
  // one, the panel says so instead of showing a stale forecast.
  const latest = packets.at(-1);
  const latestAt = latest ? new Date(latest.received_at) : null;
  const latestTempC = series(packets, "temp_c").at(-1)?.value;

  // Six equal cards, three to a row: readings in the first two columns
  // (blue on the left, aqua in the middle), forecasts in the third.
  return (
    <div className="dashboard">
      <header className="header">
        <div>
          <h1>Gale</h1>
          <p className="subtitle">Live readings from an ESP32-S3 and a BME680 sensor in Morningside Heights</p>
        </div>
        <DigitalClock />
      </header>

      <main className="grid">
        <SensorTile
          label="Temperature"
          points={series(packets, "temp_c", cToF)}
          unit="°F"
          decimals={1}
          color="var(--series-1)"
          note={latestTempC === undefined ? undefined : `${latestTempC.toFixed(1)} °C`}
        />
        <SensorTile label="Humidity" points={series(packets, "rh_pct")} unit="%" decimals={1} color="var(--series-3)" />
        <MlpPanel forecast={latest?.forecast ?? null} at={latestAt} />
        <SensorTile
          label="Pressure"
          points={series(packets, "p_hpa")}
          unit="hPa"
          decimals={2}
          color="var(--series-1)"
          note="at the sensor"
        />
        <SensorTile
          label="Gas resistance"
          points={series(packets, "gas_kohm")}
          unit="kΩ"
          decimals={1}
          color="var(--series-3)"
          note="higher means fewer VOCs"
        />
        <ZambrettiPanel zambretti={latest?.zambretti ?? null} at={latestAt} />
      </main>

      <StatusLine health={health} error={error} />
    </div>
  );
}
