# How Gale Works

One-page architecture overview of the live weather station, C++ core, training pipeline, and benchmark harness.

## Live Pipeline

```
  [BME680 Sensor] --(I2C, 60 s fixed grid)--> [ESP32-S3 (src/main.cpp + lib/hal)]
                                                     |
                                                     | calls pure header-only C++
                                                     v
                                          [lib/core (namespace wx)]
                                          - Strong units (Pressure, Temperature, ...)
                                          - StaticRingBuffer (6 h history, explicit gaps)
                                          - Zambretti (1915 constexpr table)
                                          - MLP 12->32->32->3 (constexpr weights.hpp)
                                                     |
                                                     | HTTPS POST /ingest (JSON)
                                                     v
                                       [Render: server/receiver.py]
                                                     |
                                                     | INSERT / SELECT
                                                     v
                                            [Supabase Postgres]
                                                     ^
                                                     | GET /history, /health (5 s poll)
                                                     |
                                        [Vercel: dashboard/ (React)]
```

## Codebase Boundaries

- **`lib/core/src/wx/` (`namespace wx`):** Pure, header-only C++23. No heap allocation, no exceptions, no globals except `constexpr` data. Compiles identically with host compilers (Clang/GCC) and Xtensa GCC on the ESP32-S3.
- **`lib/hal/src/wx/hal/` (`namespace wx::hal`):** Hardware abstraction layer (BME680 I2C, Wi-Fi, RAII HTTPS, NVS settings, OTA with rollback, watchdog, flash history store).
- **`src/main.cpp`:** Thin imperative shell (`setup()` / `loop()`) sampling on a fixed 60 s grid.
- **`train/`:** Python data fetch (KNYC 2018-2025 ASOS), PyTorch training (2018-2024 only), and code generation (`weights.hpp` + `data/golden.csv`).
- **`host/`:** Host-side golden test runner and 2025 backtest (Chart A).
- **`bench/`:** Slow baseline implementations (Ladder steps 1-3) and alternative dispatch mechanisms (virtual, CRTP, concept for Chart C) kept strictly outside `lib/core/`.
- **`results/`:** `results.csv` (every measurement tagged with git commit hash) and generated charts.

## Firmware Deployment & Safety

- Pushing changes under `src/`, `lib/`, `include/`, or `platformio.ini` to `main` runs `.github/workflows/firmware.yml`:
  1. Host tests (`pio test -e native`)
  2. Firmware build (`pio run -e esp32s3`)
  3. Force-push of `firmware.bin` + `version.txt` to the `firmware` branch
- The live ESP32-S3 polls the `firmware` branch every minute, flashes new images, and automatically rolls back if it fails to reach GitHub within 15 minutes.
- **Rule:** Never push untested firmware to `main`. Bench firmware lives in `[env:esp32s3-bench]` and is flashed manually over USB.
