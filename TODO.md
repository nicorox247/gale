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

- [ ] `kStationAltitude` in `include/config.hpp` is still a placeholder
      (`0.0_m`) — Zambretti's sea-level pressure correction needs the
      board's real measured elevation (~0.12 hPa per metre of error).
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

- [ ] Zambretti forecaster: done (`lib/core/src/wx/zambretti.hpp`, Tier 0
      baseline), feeding into telemetry as `"zambretti"`.
- [ ] Neural network forecaster: not started. Needs training data, a model,
      on-chip inference (e.g. TFLite Micro or similar), and a second
      telemetry field to compare against Zambretti.
- [ ] Comparison/evaluation between the two forecasters: not started —
      depends on the NN existing first.

## Nice to have

- [ ] Dashboard: once there's a second forecast field, add a panel
      comparing Zambretti vs. the NN side by side.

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
