# TODO

## Deployment (done)

- [x] Repo transferred from Radyko to nicorox247 (Vercel's GitHub App kept
      failing to link under Radyko's ownership; transferring was simpler
      than chasing that down).
- [x] `server/receiver.py` deployed on Render (`render.yaml`), backed by
      Supabase Postgres — confirmed live at https://wx-receiver.onrender.com
      (`/health` shows real packets arriving).
- [x] Board's `github_token` reissued under nicorox247 after the transfer
      (the old one, from Radyko's account, lost repo access post-transfer —
      confirmed via `contents/version.txt?ref=firmware` returning 200).
- [x] `kFirmwareVersionUrl`/`kFirmwareImageUrl` in `include/config.hpp`
      repointed from `Radyko/gale` to `nicorox247/gale` (was relying on
      GitHub's redirect before; now explicit). Needs a firmware push through
      CI to actually reach the board.
- [ ] Deploy `dashboard/` on Vercel: root directory `dashboard`, env var
      `VITE_API_BASE=https://wx-receiver.onrender.com`. Should be unblocked
      now that nicorox247 owns the repo outright.
- [ ] Once the Vercel URL exists, set `CORS_ORIGINS` on Render to that
      origin (it's wide open to `*` for now, fine for local dev only).
- [ ] Over USB: `set url https://wx-receiver.onrender.com/ingest` + `reboot`,
      so the board posts to the public receiver instead of a laptop's LAN IP.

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
