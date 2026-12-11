// The MLP's 6-hour forecast, as computed on the board (lib/core/src/wx/mlp.hpp).
import type { MlpForecast } from "../api";
import { cToF, formatTime } from "../format";

interface Props {
  forecast: MlpForecast | null;
  at: Date | null; // when the packet carrying it arrived
}

export function MlpPanel({ forecast, at }: Props) {
  return (
    <section className="card">
      <div className="card-head">
        <h2 className="card-title">Neural network forecast</h2>
        <span className="card-tag">next 6 h</span>
      </div>
      <div className="card-note">12 → 32 → 32 → 3 network, running in C++ on the chip</div>

      {forecast ? (
        <>
          <div className="stats">
            <div>
              <div className="stat-label">Chance of rain</div>
              <div className="stat-value">
                {Math.round(forecast.rain_prob * 100)}
                <span className="unit">%</span>
              </div>
              <div className="meter" aria-hidden="true">
                <div className="meter-fill" style={{ width: `${forecast.rain_prob * 100}%` }} />
              </div>
            </div>
            <div>
              <div className="stat-label">Temperature</div>
              <div className="stat-value">
                {cToF(forecast.temp_6h_c).toFixed(1)}
                <span className="unit">°F</span>
              </div>
              <div className="stat-sub">{forecast.temp_6h_c.toFixed(1)} °C</div>
            </div>
            <div>
              <div className="stat-label">Pressure</div>
              <div className="stat-value">
                {forecast.p_6h_hpa.toFixed(1)}
                <span className="unit">hPa</span>
              </div>
              <div className="stat-sub">at sea level</div>
            </div>
          </div>
          <div className="card-foot">
            <strong>1,571 parameters · 6 KB in flash</strong>
            {at && <span>{formatTime(at)}</span>}
          </div>
        </>
      ) : (
        <p className="waiting">Waiting for 6 hours of history and a synced clock.</p>
      )}
    </section>
  );
}
