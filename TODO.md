# TODO

## Deployment (in progress)

- [ ] Radyko grants the Render GitHub App access to this repo, then invites
      you to the Render Team (see conversation/notes — repo ownership can't
      be delegated around this, it's a one-time ~1 minute step on his end).
- [ ] Deploy `server/receiver.py` on Render from `render.yaml` (Blueprint);
      set `DATABASE_URL` in the service's Environment tab.
- [ ] Deploy `dashboard/` on Vercel: root directory `dashboard`, env var
      `VITE_API_BASE` = the Render service's public URL.
- [ ] Once both URLs exist, set `CORS_ORIGINS` on Render to the Vercel
      origin (it's wide open to `*` for now, fine for local dev only).
- [ ] Over USB: `set url https://<render-url>/ingest` + `reboot`, so the
      board posts to the public receiver instead of a laptop's LAN IP.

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
