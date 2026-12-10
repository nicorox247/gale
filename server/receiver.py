"""Receive the board's readings over Wi-Fi, store them in Postgres, and serve
them to the dashboard (see dashboard/).

    pip install -r server/requirements.txt
    echo 'DATABASE_URL=postgresql://...' >> .env   # a Supabase project's connection string
    caffeinate -i uvicorn server.receiver:app --host 0.0.0.0 --port 8000

`caffeinate -i` stops the Mac from sleeping while the receiver runs. The
board POSTs to http://<your-mac-ip>:8000/ingest (stored on the board with
`set url ...` over USB serial).
"""

from __future__ import annotations

from bisect import bisect_left
import json
import os
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import asyncpg
from dotenv import load_dotenv
from fastapi import FastAPI, HTTPException, Request
from fastapi.middleware.cors import CORSMiddleware
from fastapi.responses import PlainTextResponse

load_dotenv(Path(__file__).resolve().parent.parent / ".env")  # DATABASE_URL; an existing env var wins

# How long without a packet before the dashboard calls the board offline.
# The board samples once a minute (config.hpp's kSamplePeriod); double that
# gives one missed upload before we complain.
OFFLINE_AFTER_SECONDS = 120

# How many recent rows /health scans for seq gaps.
HEALTH_WINDOW = 200

# Max distance (seconds) between a requested 1-minute backfill slot and the
# nearest stored reading. Absorbs brief Wi-Fi drops and OTA reboots without
# fabricating data across real outages.
BACKFILL_TOLERANCE_SECONDS = 300

CREATE_TABLE_SQL = """
create table if not exists readings (
    id bigint generated always as identity primary key,
    received_at timestamptz not null default now(),
    device text,
    fw text,
    seq integer,
    t bigint,
    uptime_ms bigint,
    ok boolean,
    temp_c double precision,
    rh_pct double precision,
    p_hpa double precision,
    gas_kohm double precision,
    error text,
    zambretti text,
    forecast jsonb,
    raw text not null
);
alter table readings add column if not exists forecast jsonb;
create index if not exists readings_received_at_idx on readings (received_at);
"""

app = FastAPI(title="wx receiver")

# Wide open (default) for local dev, where the dashboard's origin keeps
# changing port. Once this is deployed publicly, set CORS_ORIGINS to the
# dashboard's real origin(s), comma-separated, e.g.
# "https://wx-dashboard.vercel.app" — a board reachable from the internet
# deserves a receiver that isn't readable from every other website too.
_cors_origins = os.environ.get("CORS_ORIGINS", "*")
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"] if _cors_origins == "*" else [o.strip() for o in _cors_origins.split(",")],
    allow_methods=["GET", "POST"],
    allow_headers=["*"],
)

_pool: asyncpg.Pool | None = None


@app.on_event("startup")
async def _connect() -> None:
    global _pool
    database_url = os.environ.get("DATABASE_URL")
    if not database_url:
        raise RuntimeError("DATABASE_URL is not set (a Supabase project's connection string)")
    _pool = await asyncpg.create_pool(database_url, min_size=1, max_size=5)
    async with _pool.acquire() as conn:
        await conn.execute(CREATE_TABLE_SQL)


@app.on_event("shutdown")
async def _disconnect() -> None:
    if _pool is not None:
        await _pool.close()


def _row_to_packet(row: asyncpg.Record) -> dict[str, Any]:
    packet: dict[str, Any] = json.loads(row["raw"])
    packet["received_at"] = row["received_at"].isoformat()
    return packet


@app.post("/ingest")
async def ingest(request: Request) -> dict[str, Any]:
    try:
        packet = await request.json()
    except json.JSONDecodeError as err:
        raise HTTPException(status_code=400, detail="body is not JSON") from err
    if not isinstance(packet, dict) or "seq" not in packet:
        raise HTTPException(status_code=422, detail="expected a packet with a seq field")

    assert _pool is not None
    async with _pool.acquire() as conn:
        await conn.execute(
            """insert into readings
                   (device, fw, seq, t, uptime_ms, ok, temp_c, rh_pct, p_hpa, gas_kohm, error, zambretti, forecast, raw)
               values ($1, $2, $3, $4, $5, $6, $7, $8, $9, $10, $11, $12, $13::jsonb, $14)""",
            packet.get("device"),
            packet.get("fw"),
            packet.get("seq"),
            packet.get("t"),
            packet.get("uptime_ms"),
            packet.get("ok"),
            packet.get("temp_c"),
            packet.get("rh_pct"),
            packet.get("p_hpa"),
            packet.get("gas_kohm"),
            packet.get("error"),
            packet.get("zambretti"),
            json.dumps(packet["forecast"]) if packet.get("forecast") is not None else None,
            json.dumps(packet),
        )
    return {"ok": True}


@app.get("/latest")
async def latest() -> dict[str, Any]:
    """The most recent packet, for a quick check from a browser."""
    assert _pool is not None
    async with _pool.acquire() as conn:
        count = await conn.fetchval("select count(*) from readings")
        row = await conn.fetchrow("select raw, received_at from readings order by received_at desc limit 1")
    return {"received": count, "latest": _row_to_packet(row) if row else None}


@app.get("/history")
async def history(limit: int = 200) -> dict[str, Any]:
    """The most recent `limit` packets, oldest first, for charting."""
    limit = max(1, min(limit, 20000))
    assert _pool is not None
    async with _pool.acquire() as conn:
        rows = await conn.fetch(
            "select raw, received_at from readings order by received_at desc limit $1", limit
        )
    packets = [_row_to_packet(row) for row in reversed(rows)]
    return {"count": len(packets), "packets": packets}


def _build_backfill_lines(
    samples: list[tuple[int, float, float, float]],
    now_s: int,
    slots: int,
    step_s: int = 60,
    tolerance_s: int = BACKFILL_TOLERANCE_SECONDS,
) -> list[str]:
    """Resample (unix_s, temp_c, rh_pct, p_hpa) rows onto the board's fixed grid.

    Returns `slots` lines, oldest first, covering `[now_s - slots*step_s .. now_s - step_s]`.
    Each line is either `temp_c,rh_pct,p_hpa` or `-` when no reading falls within
    `tolerance_s` of that grid point.
    """
    if not samples:
        return ["-"] * slots

    ordered = sorted(samples, key=lambda s: s[0])
    timestamps = [s[0] for s in ordered]
    lines: list[str] = []

    for i in range(slots):
        target = now_s - (slots - i) * step_s
        idx = bisect_left(timestamps, target)
        best: tuple[int, float, float, float] | None = None
        best_dist = tolerance_s + 1
        for cand_idx in (idx - 1, idx):
            if 0 <= cand_idx < len(ordered):
                dist = abs(timestamps[cand_idx] - target)
                if dist < best_dist:
                    best_dist = dist
                    best = ordered[cand_idx]
        if best is not None and best_dist <= tolerance_s:
            _, temp_c, rh_pct, p_hpa = best
            lines.append(f"{temp_c:.2f},{rh_pct:.2f},{p_hpa:.4f}")
        else:
            lines.append("-")
    return lines


@app.get("/backfill", response_class=PlainTextResponse)
async def backfill(
    device: str | None = None,
    minutes: int = 360,
    now: int | None = None,
    step: int = 60,
) -> PlainTextResponse:
    """Compact plain-text history for hydrating the board's ring buffer on boot.

    One line per slot, oldest first (`temp_c,rh_pct,p_hpa` or `-` for a gap),
    so the ESP32 can stream-parse it with zero heap allocation and no JSON parser.
    """
    slots = max(1, min(minutes, 720))
    step_s = max(1, min(step, 3600))
    now_s = now if (now is not None and now > 1_700_000_000) else int(datetime.now(timezone.utc).timestamp())
    tolerance_s = max(step_s, BACKFILL_TOLERANCE_SECONDS)

    # Extra 60 s slack on the SQL window for clock skew between board and server.
    window_start = datetime.fromtimestamp(now_s - slots * step_s - tolerance_s - 60, tz=timezone.utc)
    window_end = datetime.fromtimestamp(now_s + tolerance_s + 60, tz=timezone.utc)

    assert _pool is not None
    async with _pool.acquire() as conn:
        if device:
            rows = await conn.fetch(
                """select t, received_at, temp_c, rh_pct, p_hpa
                   from readings
                   where device = $1
                     and ok is true
                     and temp_c is not null and rh_pct is not null and p_hpa is not null
                     and received_at >= $2 and received_at <= $3
                   order by received_at asc""",
                device,
                window_start,
                window_end,
            )
        else:
            rows = await conn.fetch(
                """select t, received_at, temp_c, rh_pct, p_hpa
                   from readings
                   where ok is true
                     and temp_c is not null and rh_pct is not null and p_hpa is not null
                     and received_at >= $1 and received_at <= $2
                   order by received_at asc""",
                window_start,
                window_end,
            )

    samples: list[tuple[int, float, float, float]] = []
    for row in rows:
        row_t = row["t"]
        ts = int(row_t) if (row_t is not None and row_t > 1_700_000_000) else int(row["received_at"].timestamp())
        samples.append((ts, float(row["temp_c"]), float(row["rh_pct"]), float(row["p_hpa"])))

    lines = _build_backfill_lines(samples, now_s=now_s, slots=slots, step_s=step_s, tolerance_s=tolerance_s)
    return PlainTextResponse("\n".join(lines) + "\n")


@app.get("/health")
async def health() -> dict[str, Any]:
    """Whether the board looks alive right now, and why if it doesn't."""
    assert _pool is not None
    async with _pool.acquire() as conn:
        last = await conn.fetchrow(
            "select seq, fw, device, ok, received_at from readings order by received_at desc limit 1"
        )
        seq_rows = await conn.fetch(
            "select seq from readings order by received_at desc limit $1", HEALTH_WINDOW
        )

    if last is None:
        return {"online": False, "reason": "no packet received yet", "last_seen": None}

    age_s = (datetime.now(timezone.utc) - last["received_at"]).total_seconds()
    online = age_s < OFFLINE_AFTER_SECONDS

    seqs = [r["seq"] for r in reversed(seq_rows) if r["seq"] is not None]
    gaps = sum(1 for a, b in zip(seqs, seqs[1:]) if b not in (a + 1, 0))  # 0 = the board rebooted

    return {
        "online": online,
        "reason": None if online else f"last packet {age_s:.0f}s ago (> {OFFLINE_AFTER_SECONDS}s)",
        "last_seen": last["received_at"].isoformat(),
        "seq": last["seq"],
        "firmware": last["fw"],
        "device": last["device"],
        "ok": last["ok"],
        "gaps_in_history": gaps,
        "packets_in_history": len(seqs),
    }
