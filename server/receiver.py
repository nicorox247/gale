"""Receive the board's readings over Wi-Fi, append them to data/wifi.jsonl,
and serve them to the dashboard (see dashboard/).

    pip install -r server/requirements.txt
    caffeinate -i uvicorn server.receiver:app --host 0.0.0.0 --port 8000

`caffeinate -i` stops the Mac from sleeping while the receiver runs. The
board POSTs to http://<your-mac-ip>:8000/ingest (stored on the board with
`set url ...` over USB serial).
"""

from __future__ import annotations

import json
from collections import deque
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from fastapi import FastAPI, HTTPException, Request
from fastapi.middleware.cors import CORSMiddleware

DATA = Path(__file__).resolve().parent.parent / "data" / "wifi.jsonl"

# How long without a packet before the dashboard calls the board offline.
# The board samples once a minute (config.hpp's kSamplePeriod); double that
# gives one missed upload before we complain.
OFFLINE_AFTER_SECONDS = 120

# Kept in memory for /history; also persisted to DATA, so a restart loses
# the in-memory ring but not the data (reloaded from DATA on startup below).
_HISTORY_LIMIT = 2000
_history: deque[dict[str, Any]] = deque(maxlen=_HISTORY_LIMIT)

app = FastAPI(title="wx receiver")

# Dev-only: wide open so a Vite dev server on any port can read it. Narrow
# this to the dashboard's real origin before pointing a public deployment
# at a board that leaves the house network.
app.add_middleware(
    CORSMiddleware,
    allow_origins=["*"],
    allow_methods=["GET", "POST"],
    allow_headers=["*"],
)


@app.on_event("startup")
def _load_existing_history() -> None:
    if not DATA.exists():
        return
    lines = DATA.read_text().splitlines()[-_HISTORY_LIMIT:]
    for line in lines:
        try:
            _history.append(json.loads(line))
        except json.JSONDecodeError:
            continue


@app.post("/ingest")
async def ingest(request: Request) -> dict[str, Any]:
    try:
        packet = await request.json()
    except json.JSONDecodeError as err:
        raise HTTPException(status_code=400, detail="body is not JSON") from err
    if not isinstance(packet, dict) or "seq" not in packet:
        raise HTTPException(status_code=422, detail="expected a packet with a seq field")

    packet["received_at"] = datetime.now(timezone.utc).isoformat()
    DATA.parent.mkdir(exist_ok=True)
    with DATA.open("a") as out:
        out.write(json.dumps(packet) + "\n")
    _history.append(packet)
    return {"ok": True}


@app.get("/latest")
def latest() -> dict[str, Any]:
    """The most recent packet, for a quick check from a browser."""
    return {"received": len(_history), "latest": _history[-1] if _history else None}


@app.get("/history")
def history(limit: int = 200) -> dict[str, Any]:
    """The most recent `limit` packets, oldest first, for charting."""
    limit = max(1, min(limit, _HISTORY_LIMIT))
    packets = list(_history)[-limit:]
    return {"count": len(packets), "packets": packets}


@app.get("/health")
def health() -> dict[str, Any]:
    """Whether the board looks alive right now, and why if it doesn't."""
    if not _history:
        return {"online": False, "reason": "no packet received yet", "last_seen": None}

    last = _history[-1]
    received_at = datetime.fromisoformat(last["received_at"])
    age_s = (datetime.now(timezone.utc) - received_at).total_seconds()
    online = age_s < OFFLINE_AFTER_SECONDS

    seqs = [p["seq"] for p in _history if "seq" in p]
    gaps = sum(1 for a, b in zip(seqs, seqs[1:]) if b not in (a + 1, 0))  # 0 = the board rebooted

    return {
        "online": online,
        "reason": None if online else f"last packet {age_s:.0f}s ago (> {OFFLINE_AFTER_SECONDS}s)",
        "last_seen": last["received_at"],
        "seq": last.get("seq"),
        "firmware": last.get("fw"),
        "device": last.get("device"),
        "ok": last.get("ok"),
        "gaps_in_history": gaps,
        "packets_in_history": len(_history),
    }
