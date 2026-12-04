"""Receive the board's readings over Wi-Fi and append them to data/wifi.jsonl.

    pip install -r server/requirements.txt
    caffeinate -i uvicorn server.receiver:app --host 0.0.0.0 --port 8000

`caffeinate -i` stops the Mac from sleeping while the receiver runs. The
board POSTs to http://<your-mac-ip>:8000/ingest (stored on the board with
`set url ...` over USB serial).
"""

from __future__ import annotations

import json
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

from fastapi import FastAPI, HTTPException, Request

DATA = Path(__file__).resolve().parent.parent / "data" / "wifi.jsonl"

app = FastAPI(title="wx receiver")
_latest: dict[str, Any] = {}
_count = 0


@app.post("/ingest")
async def ingest(request: Request) -> dict[str, Any]:
    global _latest, _count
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
    _latest, _count = packet, _count + 1
    return {"ok": True}


@app.get("/latest")
def latest() -> dict[str, Any]:
    """The most recent packet, for a quick check from a browser."""
    return {"received": _count, "latest": _latest}
