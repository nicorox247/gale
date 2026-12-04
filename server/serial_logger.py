"""Log the board's readings from USB serial to data/serial.jsonl.

Works with no Wi-Fi at all: plug the board in and run

    python server/serial_logger.py            # finds the port itself
    python server/serial_logger.py --port /dev/cu.usbserial-1410

Lines starting with '{' are readings and are appended to the log with the
Mac's receive time; lines starting with '#' are diagnostics and are echoed.
Close `pio device monitor` first: only one program can hold the port.

Anything you type followed by Enter is sent to the board, so the board's
commands work while logging: `r` = read the sensor now, `i` = scan I2C.
"""

from __future__ import annotations

import argparse
import json
import sys
import threading
import time
from datetime import datetime, timezone
from pathlib import Path

import serial
from serial.tools import list_ports

DATA = Path(__file__).resolve().parent.parent / "data" / "serial.jsonl"
PORT_HINTS = ("usbserial", "usbmodem", "wchusbserial", "SLAB_USBtoUART", "ttyUSB", "ttyACM")

_link: serial.Serial | None = None  # the open port, shared with the stdin thread


def forward_stdin() -> None:
    """Send each line typed in this terminal to the board (e.g. 'r' + Enter)."""
    for line in sys.stdin:
        link = _link
        if link is None or not link.is_open:
            print("# logger: board not connected; command dropped", file=sys.stderr)
            continue
        try:
            link.write(line.encode())
        except serial.SerialException as err:
            print(f"# logger: could not send command ({err})", file=sys.stderr)


def find_port() -> str | None:
    for port in list_ports.comports():
        if any(hint in port.device for hint in PORT_HINTS):
            return port.device
    return None


def run(port: str, baud: int) -> None:
    global _link
    DATA.parent.mkdir(exist_ok=True)
    print(f"logging {port} -> {DATA}  (type r + Enter for a reading now)", file=sys.stderr)
    with serial.Serial(port, baud, timeout=2) as link, DATA.open("a", buffering=1) as out:
        _link = link
        try:
            _log_lines(link, out)
        finally:
            _link = None


def _log_lines(link: serial.Serial, out) -> None:
    while True:
        raw = link.readline()
        if not raw:
            continue
        line = raw.decode("utf-8", errors="replace").strip()
        if line.startswith("{"):
            try:
                record = json.loads(line)
            except json.JSONDecodeError:
                print(f"# skipped malformed line: {line}", file=sys.stderr)
                continue
            record["received_at"] = datetime.now(timezone.utc).isoformat()
            out.write(json.dumps(record) + "\n")
            print(line)
        elif line:
            print(line, file=sys.stderr)


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--port", help="serial device (default: auto-detect)")
    parser.add_argument("--baud", type=int, default=115200)
    args = parser.parse_args()

    threading.Thread(target=forward_stdin, daemon=True).start()
    while True:  # survive unplugging and replugging the board
        port = args.port or find_port()
        if port is None:
            print("no board found; retrying in 3 s", file=sys.stderr)
            time.sleep(3)
            continue
        try:
            run(port, args.baud)
        except serial.SerialException as err:
            print(f"serial error ({err}); reconnecting in 3 s", file=sys.stderr)
            time.sleep(3)
        except KeyboardInterrupt:
            return


if __name__ == "__main__":
    main()
