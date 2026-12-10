# Architectural & Modeling Decisions

Every choice with a real alternative is logged here before or alongside implementation.

## D-001: No HRRR / external numerical weather prediction inputs
Decision: The forecaster runs solely on local station observations (pressure, temperature, humidity, time) and historical Central Park (KNYC) ASOS data for training.
Alternatives considered: Pulling HRRR / NOAA forecast grids as model features.
Why: Keeps the ESP32-S3 self-contained and focuses the project on modern C++ zero-overhead inference rather than external data plumbing.
Evidence: Project scope agreement.

## D-003: Model scope — Persistence, Zambretti, MLP (12 -> 32 -> 32 -> 3), optional Linear
Decision: Compare Persistence (yardstick), 1915 Zambretti (rule-based baseline), MLP `12 -> 32 -> 32 -> 3` (the live model, plus 128 and 512 for the S3 size sweep), and an optional single-layer linear model (`Dense<12, 3>`).
Alternatives considered: Larger model families, multi-threaded inference on ESP32-S3, battery/energy benchmarks.
Why: Focused scope that directly supports Charts A-D without unmeasured claims.
Evidence: Project brief (`D-003`).

## D-004: Live board integration requirements
Decision: Before deploying the MLP to the live board, expand the history ring buffer to 6 h (`kHistorySlots = 361`), set the real `kStationAltitude`, compute identical features in C++, unify the telemetry JSON schema with a `forecast` field, and display it next to Zambretti on the dashboard.
Alternatives considered: Running only 3 h features or keeping duplicated JSON schemas in C++/Python/TypeScript.
Why: 6 h pressure trend is a core feature; single schema prevents silent drift; golden tests must validate raw readings -> forecast end-to-end.
Evidence: Project brief (`D-004`).

## D-005: Separate non-published bench environment in PlatformIO
Decision: Add `[env:esp32s3-bench]` to `platformio.ini` while keeping `default_envs = esp32s3` unchanged.
Alternatives considered: Temporarily modifying `[env:esp32s3]` during benchmarking.
Why: `.github/workflows/firmware.yml` builds and OTA-publishes `[env:esp32s3]` on pushes to `main`. Keeping bench firmware in its own environment ensures it can never accidentally overwrite the live station.
Evidence: `.github/workflows/firmware.yml`, `platformio.ini`.

## D-006: Train on ASOS altimeter setting (`alti` in hPa) with physical bounds
Decision: Use IEM ASOS routine hourly METAR (`report_type=3`) altimeter setting (`alti * 33.8638866667` hPa) rather than `mslp`, treat trace precip (`T`) as `0.0` in, and drop rows outside physical bounds (`870..1085` hPa, `-40..60` °C, `1..100` % RH).
Alternatives considered: Using `mslp` (temperature-corrected sea-level pressure).
Why: `to_sea_level()` in `lib/core/src/wx/zambretti.hpp` uses the International Standard Atmosphere formula with no temperature term, matching `alti`. Audit of 2018-2025 KNYC (69,985 rows) also showed `alti` has 2.7x fewer missing values than `mslp` (269 vs. 722) and caught corrupt outlier rows (`max |alti_hpa - mslp| = 816.77 hPa`).
Evidence: `python train/fetch_data.py` audit output on `data/knyc_raw.csv`.

## D-007: Exact 12 input features and 3 six-hour-ahead targets
Decision: Use 12 features computable identically in Python and C++ from BME680 + 6 h ring buffer + NTP UTC clock:
  0. `pressure_hpa` (sea-level pressure now, hPa)
  1. `dp_3h_hpa` (pressure now - pressure 3 h ago, hPa)
  2. `dp_6h_hpa` (pressure now - pressure 6 h ago, hPa)
  3. `temp_c` (temperature now, °C)
  4. `rh_pct` (relative humidity now, %)
  5. `dewpoint_dep_c` (`temp_c - dewpoint_c`, via Magnus-Tetens `b=17.625, c=243.04` from `temp_c` and `rh_pct`)
  6. `dt_3h_c` (temperature now - temperature 3 h ago, °C)
  7. `drh_3h_pct` (humidity now - humidity 3 h ago, %)
  8. `sin_hour` (`sin(2*pi * hour_utc / 24.0)`)
  9. `cos_hour` (`cos(2*pi * hour_utc / 24.0)`)
 10. `sin_doy` (`sin(2*pi * day_of_year / 365.25)`)
 11. `cos_doy` (`cos(2*pi * day_of_year / 365.25)`)
Targets (6 h ahead):
  0. `rain_6h`: 1 if sum of `p01i` over `(t+1h .. t+6h]` >= 0.01 in, else 0 (probability via sigmoid)
  1. `temp_6h_c`: temperature at `t+6h` (°C; reported as MAE in °F via `* 1.8`)
  2. `pressure_6h_hpa`: sea-level pressure at `t+6h` (hPa)
Alternatives considered: Using ASOS's reported `dwpc` column; omitting 3 h temperature/humidity deltas (10 features).
Why: Computing dewpoint from `temp_c` and `rh_pct` via Magnus guarantees exact parity between Python and C++ (the BME680 has no separate dewpoint sensor). Adding `dt_3h_c` and `drh_3h_pct` uses data already in the 6 h ring buffer and brings the input vector cleanly to 12.
Evidence: `train/features.py` (to be matched by `lib/core/src/wx/features.hpp` to `< 1e-5`).

## D-008: Zambretti rain-letter mapping (decided before evaluating 2025)
Decision: For rain scoring in Chart A, Zambretti letters `'N'` through `'Z'` (indices 13-25, from "Showery, bright intervals" through "Stormy, much rain") count as predicting rain (`1.0`); letters `'A'` through `'M'` count as no rain (`0.0`).
Alternatives considered: Including `'E'`/`'G'`/`'H'`/`'I'`/`'K'` ("possible showers" / "fairly fine, showery").
Why: `'N'..'Z'` is a clean monotonic cutoff on the A-Z barometer scale corresponding to unsettled/showery/rainy regimes, fixed a priori before running any 2025 backtest.
Evidence: `zambretti_detail::kText` in `lib/core/src/wx/zambretti.hpp`.

## D-009: Station elevation for sea-level pressure reduction (`kStationAltitude = 37.5_m`)
Decision: Set `kStationAltitude = 37.5_m` in `include/config.hpp` for the outdoor board at Broadway & W 113th St, Morningside Heights, NYC.
Alternatives considered: Keeping the `0.0_m` placeholder (which introduces ~4.5 hPa systematic sea-level pressure error at ~0.12 hPa/m).
Why: Topographic elevation at Broadway & 113th St is ~35-40 m (115-130 ft) above sea level; 37.5 m centers that range so `to_sea_level()` matches KNYC ASOS altimeter setting.
Evidence: Topographic elevation lookup for Broadway & W 113th St, Morningside Heights, Manhattan; `include/config.hpp`.
