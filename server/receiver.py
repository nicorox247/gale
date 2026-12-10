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

import json
import os
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

import asyncpg
from dotenv import load_dotenv
from fastapi import FastAPI, HTTPException, Request
from fastapi.middleware.cors import CORSMiddleware

load_dotenv(Path(__file__).resolve().parent.parent / ".env")  # DATABASE_URL; an existing env var wins

# How long without a packet before the dashboard calls the board offline.
# The board samples once a minute (config.hpp's kSamplePeriod); double that
# gives one missed upload before we complain.
OFFLINE_AFTER_SECONDS = 120

# How many recent rows /health scans for seq gaps.
HEALTH_WINDOW = 200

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
    limit = max(1, min(limit, 2000))
    assert _pool is not None
    async with _pool.acquire() as conn:
        rows = await conn.fetch(
            "select raw, received_at from readings order by received_at desc limit $1", limit
        )
    packets = [_row_to_packet(row) for row in reversed(rows)]
    return {"count": len(packets), "packets": packets}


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
