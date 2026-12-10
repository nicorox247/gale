# Dashboard

A React dashboard for `server/receiver.py`: live charts for temperature
(with a °F/°C toggle), humidity, pressure and gas resistance; a Zambretti
forecast widget (current forecast, recent changes, an expandable A-Z
legend); a status banner that answers "is the board actually online right
now" — last-seen time, firmware version, `seq` gaps (missed uploads); and a
digital clock in the header showing Eastern Time with a sunrise/sun/
sunset/moon icon (a real sunrise/sunset calculation for Manhattan, not
fixed clock-hour bands — see `src/sunTimes.ts`). All without the Google
Sheet.

## Run it

```sh
# 1. the receiver (from the repo root)
source .venv/bin/activate
export DATABASE_URL=postgresql://...   # a Supabase project's connection string
uvicorn server.receiver:app --host 0.0.0.0 --port 8000

# 2. the dashboard
cd dashboard
npm install
npm run dev
```

Open the printed `http://localhost:5173`. It polls the receiver every 5 s.

To point it at a different receiver (e.g. once this is hosted somewhere
public instead of your laptop), copy `.env.example` to `.env.local` and set
`VITE_API_BASE`.

## Getting the board to post here instead of the Sheet

Over USB serial (or `tools/provision.py`):

```text
set url http://<your-ip>:8000/ingest
reboot
```

The board and the receiver need to be reachable from each other: on the
same Wi-Fi for a laptop running the receiver, or a public URL if the
receiver is deployed somewhere. Switching the *deployed* board (at a
teammate's house) back and forth between the Sheet and this dashboard means
physically doing this over USB there — it's not remote-configurable yet.

## Notes

- `server/receiver.py`'s CORS defaults to wide open (`allow_origins=["*"]`)
  for local dev, via the `CORS_ORIGINS` env var. The deployed receiver has
  this locked to `https://gale-sigma.vercel.app` (exact match, no trailing
  slash) — add `http://localhost:5173` as a second comma-separated origin
  there if you need local dev against the deployed receiver too.
- `/health`'s online/offline threshold (`OFFLINE_AFTER_SECONDS`) assumes the
  board's default 60 s sample period; adjust it if `WX_SAMPLE_SECONDS`
  changes.
