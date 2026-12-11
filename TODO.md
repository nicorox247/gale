# TODO

## Deployment (done)

- [x] Repo transferred from Radyko to nicorox247 (Vercel's GitHub App kept
      failing to link under Radyko's ownership; transferring was simpler
      than chasing that down).
- [x] `server/receiver.py` deployed on Render (`render.yaml`), backed by
      Supabase Postgres. Render's free tier doesn't support Team invites, so
      this is its own service under nicorox247 (`wx-receiver-f93z`), separate
      from the teammate's original one — that one can be spun down.
- [x] Board's `github_token` reissued under nicorox247 after the transfer
      (the old one, from Radyko's account, lost repo access post-transfer —
      confirmed via `contents/version.txt?ref=firmware` returning 200).
- [x] `kFirmwareVersionUrl`/`kFirmwareImageUrl` in `include/config.hpp`
      repointed from `Radyko/gale` to `nicorox247/gale` (was relying on
      GitHub's redirect before; now explicit). Shipped through CI, confirmed
      the board can read `version.txt`/`firmware.bin` under the new path.
- [x] `dashboard/` deployed on Vercel at https://gale-sigma.vercel.app, env
      var `VITE_API_BASE=https://wx-receiver-f93z.onrender.com`.
- [x] `CORS_ORIGINS` on Render set to `https://gale-sigma.vercel.app`
      (exact match, no trailing slash — confirmed unrelated origins now get
      no `access-control-allow-origin` header back).
- [x] Board's `url` repointed to `https://wx-receiver-f93z.onrender.com/ingest`
      via `tools/provision.py` — confirmed posting without a laptop involved.
      (Gotcha hit along the way: re-running `provision.py` for an unrelated
      setting resends *every* value currently in `.env`, so a stale
      `WX_UPLOAD_URL` silently reverted the board back to the old Google
      Sheet URL. Keep `.env` in sync with whatever the board should actually
      be pointed at before every run.)

## Google Sheet

- [ ] The Sheet stopped getting new rows once the board's `url` was pointed
      at our own receiver (only one `url` slot exists today). Decide: leave
      the Sheet retired, or have the receiver forward each packet to the
      Sheet's Apps Script URL server-side (`tools/google-sheet/Code.gs`'s
      `doPost` just needs a JSON body with a `seq` field — no firmware
      change required for this option).

## Firmware / config

- [x] `kStationAltitude` in `include/config.hpp` set to `37.5_m` (Broadway &
      W 113th St, Morningside Heights, D-009) — was a `0.0_m` placeholder,
      which introduced ~4.5 hPa of systematic sea-level pressure error.
- [ ] (Future, not started) Remote config over GitHub so the board's `url`
      can be changed with a `git push` instead of a USB trip — scoped in
      conversation but not built. Needs a decision on committing the URL to
      the repo, since the firmware currently treats it as secret
      (`is_secret()` in `command.hpp`).
- [x] Zambretti's pressure-trend ring buffer persisted to NVS flash
      (`lib/hal/src/wx/hal/history_store.hpp`/`.cpp`), saved every 10 pushes
      (~10 min) to limit flash wear. Restored on boot only if a snapshot of
      the exact same size exists and is no older than ~12 min — bridges a
      reboot/OTA update without resetting the 3h trend window, but a board
      offline for longer (e.g. a day) correctly discards the stale snapshot
      and starts fresh.

## Modeling (the actual point of the project)

- [x] Zambretti forecaster: done (`lib/core/src/wx/zambretti.hpp`, Tier 0
      baseline), feeding into telemetry as `"zambretti"`.
- [x] MLP-32 forecaster (teammate's `feat/mlp-forecaster`, merged to `main`):
      `12 -> 32 -> 32 -> 3` network (`lib/core/src/wx/mlp.hpp`,
      `features.hpp`, `weights.hpp`), independent of Zambretti (not fed its
      rank as a feature), predicting 6h-ahead rain probability, temperature,
      and pressure. Trained on 2018-2024 KNYC ASOS data
      (`train/fetch_data.py`, `train/train.py`, `train/export.py`), decisions
      logged in `DECISIONS.md` (D-001..D-009).
        - Live on the board: `src/main.cpp`'s `mlp_now()` runs it every
          reading against the 6 h ring buffer (`kHistorySlots = 361`), with
          a receiver-backed boot-time backfill (`try_backfill_history()`,
          `GET /backfill` in `server/receiver.py`) so it doesn't need to wait
          6 real hours after a reboot. Confirmed streaming via `/latest`.
        - Dashboard widget shipped: `ForecastCard.tsx` renders rain %, +6h
          temp, +6h pressure next to Zambretti.
        - Evaluated against Persistence, Zambretti, and a Linear baseline on
          a real 2025 backtest (`host/backtest.cpp` -> `results/backtest_2025.csv`,
          `results/chart_a_accuracy.png`): MLP-32 wins on all three targets
          (rain skill +31.4%, temp skill +46.6%, pressure skill +41.6%).
          Notably, Zambretti alone scored *worse* than naive persistence on
          rain (skill -47.4%) over this period.
        - C++ vs. Python/PyTorch training & inference speed benchmarked
          (`bench/`, `results/results.csv`, `chart_b_ladder_*.png`,
          `chart_c_interface_*.png`, `chart_d_cpp_vs_python.png`) on both
          host and the physical ESP32-S3 (`[env:esp32s3-bench]`, never
          published by CI — see `DECISIONS.md` D-005).
- [ ] My earlier from-scratch NN forecaster (`ml/train.py`,
      `lib/core/src/wx/nn_forecast.hpp`/`nn_weights.hpp`) is now orphaned —
      superseded by the teammate's MLP above, written and host-tested but
      never wired into `main.cpp`. Not deleted yet: waiting to talk to the
      teammate before retiring it.

## Nice to have

- [ ] Dashboard: once there's enough live data, add a running
      accuracy/calibration check comparing the MLP's and Zambretti's
      predictions against what actually happened.

## Dashboard polish (done)

- [x] Zambretti forecast widget (`ForecastCard.tsx`): current forecast,
      recent-change history, and an expandable A-Z legend — replaced an
      earlier tab-based layout.
- [x] Digital clock (Eastern Time) in the header, with an icon (sunrise /
      sun / sunset / moon) based on a real sunrise/sunset calculation for
      Manhattan's coordinates (`src/sunTimes.ts`) — not just fixed clock-hour
      bands, so it tracks the actual seasonal shift and DST correctly.
- [x] Fahrenheit/Celsius toggle on the Temperature chart (defaults to °F).
- [x] Responsive layout: Flexbox instead of CSS Grid (so the Zambretti
      widget and the metric tiles can be sized independently), with
      breakpoint-tiered `max-width` caps so tiles don't balloon when alone
      on the last row, and a single-column stack under 640px.
- [x] Sticky header (title + clock stay visible while scrolling).
- [x] `og:image`/`twitter:image` meta tags in `dashboard/index.html` for
      link-preview cards (`dashboard/public/gale_ss.png`).
