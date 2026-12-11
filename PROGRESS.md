# Progress

Phase / step: M0, M1, M2, M3 (Chart A), M4-host (bench/ + Chart D), M4-S3 (Charts B & C on ESP32-S3), and M5 (Live board + Dashboard) COMPLETE. Merged to `main`.

Done:
- **M0 (Foundation):** Branch `feat/mlp-forecaster`, `Makefile`, `.clang-format`, `DECISIONS.md` (D-001..D-009), `docs/how-it-works.md`, `[env:esp32s3-bench]` & `[env:native-san]`.
- **M1 (Data & Training):** `train/fetch_data.py`, `train/features.py`, `train/train.py`, `train/export.py` -> `lib/core/src/wx/weights.hpp`, `bench/weights_sweep.hpp`, `data/golden.csv`, `data/knyc_2025.csv`.
- **M2 (C++ Model in `lib/core/src/wx/`):** `forecaster.hpp`, `persistence.hpp`, `features.hpp`, `dense.hpp`, `mlp.hpp`, `host/golden_test.cpp`, `test/test_core/test_main.cpp` (all 100 raw-to-forecast golden rows pass `< 1e-5`).
- **M3 (Chart A — 2025 C++ Backtest):** `host/backtest.cpp` -> `results/backtest_2025.csv`, `results/chart_a_accuracy.png` (MLP-32: +31.4% rain skill, +46.6% temp skill, +41.6% pres skill; 3.072 ms serial vs. 1.993 ms parallel `std::jthread` x 8).
- **M4-host (`bench/` + Chart D):** `bench/ladder.hpp`, `bench/interfaces.hpp`, `bench/host_bench.cpp`, `bench/python_bench.py`, `results/plot_charts.py` -> `results/results.csv`, `results/chart_d_cpp_vs_python.png`, `results/chart_b_ladder_host.png`.
- **M5 (Live MLP on Board + Server + Dashboard):**
  - `include/config.hpp`: expanded `kHistorySlots` 181 -> 361 (6 h), added `kMlpWindow`/`kMlpSlots`/`kMlpAvailable`, set `kStationAltitude = 37.5_m` (Broadway & W 113th St, Morningside Heights, D-009).
  - `lib/core/src/wx/telemetry.hpp` + `docs/telemetry-schema.json`: unified JSON schema adding `"forecast": {"rain_prob", "temp_6h_c", "p_6h_hpa"}` (or `null`), updated `test/test_core/test_main.cpp`.
  - `src/main.cpp`: added `mlp_now()` running `wx::make_mlp32()` on the 6 h ring buffer and bumped JSON buffer to 512 bytes.
  - `server/receiver.py`: added idempotent `forecast jsonb` column migration + insert.
  - `dashboard/src/api.ts`, `dashboard/src/components/ForecastCard.tsx`, `dashboard/src/App.css`: renders live 6 h MLP forecast (rain %, +6 h temp °F/°C, +6 h pressure hPa) above Zambretti.
- **Merge to `main`:** `feat/mlp-forecaster` merged; live on the outdoor board (`wx-node-01`) via OTA, confirmed over serial and against the receiver's `/latest`.
- **M4-S3 (Charts B & C on ESP32-S3):** `[env:esp32s3-bench]` flashed to the physical board; cycle-accurate ladder (Chart B) and interface-dispatch (Chart C) numbers recorded into `results/results.csv` (commit `15fe7fe`). Chart B was already plotted (`chart_b_ladder_esp32s3.png`); Chart C had no plotting code until now — added `plot_chart_c()` to `results/plot_charts.py`, generating `chart_c_interface_host.png` and `chart_c_interface_esp32s3.png`. Result: virtual base / CRTP / concept dispatch land within ~0.1% of each other on both platforms — the compiler erases the abstraction either way.
- **Inference-time optimization on the live path:** the production `Dense<In, Out>` (`lib/core/src/wx/dense.hpp`) is already written at the ladder's "Step 4/5" level — compile-time-sized loops, fixed-extent `std::span` over `constexpr` flash arrays, no heap, no `std::vector` indirection. Two ladder steps benchmarked but *not* applied to the live model: Step 6 (`IRAM_ATTR` + SRAM-placed weights) and Step 7 (int8-quantized weights) — `weights.hpp` ships float32. Worth revisiting only if on-chip latency or flash headroom becomes a real constraint; current S3 numbers (tens of µs per forecast) are already far below the 1-minute sample budget.

Next:
- Nothing blocking. Optional, not started: apply Step 6/7 (IRAM placement, int8 weights) to the live `mlp.hpp` path if there's ever a reason to (there isn't one yet — see above).

Open questions:
- None.

Noticed (not fixed):
- `dashboard/node_modules` is not installed locally on this Windows machine (Vercel installs on deploy).
