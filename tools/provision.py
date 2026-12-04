"""Store Wi-Fi, upload and update settings on the board from a .env file.

    cp .env.example .env          # once; fill in your values (.env is git-ignored)
    python tools/provision.py     # board plugged in by USB (COM/UART port)

It types the board's own `set` commands over USB serial, reboots it, and
checks the result with `show`. Nothing is compiled into the firmware, so the
firmware CI builds and the board downloads stays free of secrets. Secret
values are never printed.

Close `pio device monitor` and the serial logger first: only one program can
hold the port.
"""

from __future__ import annotations

import argparse
import os
import stat
import sys
import time
from pathlib import Path

import serial

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT))
from server.serial_logger import find_port  # noqa: E402  (after the path tweak)

# .env name -> (board setting, max length, secret?). Lengths match DeviceSettings.
SETTINGS = {
    "WX_WIFI_SSID": ("ssid", 32, False),
    "WX_WIFI_PASS": ("pass", 63, True),
    "WX_UPLOAD_URL": ("url", 255, True),
    "WX_GITHUB_TOKEN": ("token", 255, True),
}
BOOT_TIMEOUT_S = 60  # Wi-Fi join (15 s) + time sync (10 s) + margin
REPLY_TIMEOUT_S = 5


def read_env(path: Path) -> dict[str, str]:
    """KEY=VALUE lines; '#' starts a comment line; optional quotes around values."""
    values: dict[str, str] = {}
    for number, line in enumerate(path.read_text().splitlines(), start=1):
        line = line.strip()
        if not line or line.startswith("#"):
            continue
        if line.startswith("export "):
            line = line[len("export "):]
        key, sep, value = line.partition("=")
        if not sep:
            sys.exit(f"{path}:{number}: expected KEY=VALUE")
        value = value.strip()
        if len(value) >= 2 and value[0] == value[-1] and value[0] in "'\"":
            value = value[1:-1]
        values[key.strip()] = value
    return values


def wait_for(link: serial.Serial, done, timeout: float, echo: bool = False) -> list[str]:
    """Read lines until done(line) is true or the timeout passes. Returns all lines read."""
    lines: list[str] = []
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        raw = link.readline()
        if not raw:
            continue
        line = raw.decode("utf-8", errors="replace").strip()
        lines.append(line)
        if echo and line.startswith("#"):
            print(f"  board {line}")
        if done(line):
            return lines
    raise TimeoutError


def send(link: serial.Serial, command: str) -> None:
    link.write((command + "\n").encode())
    link.flush()


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--env", type=Path, default=ROOT / ".env", help="settings file (default: .env at repo root)")
    parser.add_argument("--port", help="serial device (default: auto-detect)")
    parser.add_argument("--no-reboot", action="store_true", help="store only; settings apply at the next reboot")
    args = parser.parse_args()

    if not args.env.exists():
        sys.exit(f"{args.env} not found. Copy .env.example to .env and fill it in.")
    if args.env.stat().st_mode & (stat.S_IRWXG | stat.S_IRWXO):
        print(f"note: {args.env} is readable by other users on this machine; consider: chmod 600 {args.env}")

    env = read_env(args.env)
    wanted = [(name, *SETTINGS[name], env[name]) for name in SETTINGS if env.get(name)]
    if not wanted:
        sys.exit(f"{args.env} sets none of: {', '.join(SETTINGS)}")
    for name, key, limit, _secret, value in wanted:
        if len(value.encode()) > limit:
            sys.exit(f"{name} is longer than {limit} bytes; the board would refuse it")

    port = args.port or find_port()
    if port is None:
        sys.exit("no board found; plug it into the COM/UART USB port, or pass --port")
    try:
        link = serial.Serial(port, 115200, timeout=0.5)
    except serial.SerialException as err:
        sys.exit(f"cannot open {port} ({err}). Is pio device monitor or the logger still running?")

    with link:
        print(f"board on {port}")
        # Opening the port resets many boards; let a boot finish, then start clean.
        time.sleep(2.5)
        link.reset_input_buffer()

        ok = True
        for name, key, _limit, secret, value in wanted:
            send(link, f"set {key} {value}")
            try:
                reply = wait_for(link, lambda l: l.startswith(("# saved", "# not saved", "# cleared")), REPLY_TIMEOUT_S)[-1]
            except TimeoutError:
                print(f"  {key}: no answer from the board (is it running the current firmware?)")
                ok = False
                continue
            saved = reply.startswith("# saved")
            shown = "(hidden)" if secret else repr(value)
            print(f"  {key} {shown}: {'saved' if saved else reply.lstrip('# ')}")
            ok &= saved
        if not ok:
            print("some settings were not saved; fix .env and run again")
            return 1

        if args.no_reboot:
            print("stored; they take effect at the next reboot")
            return 0

        print("rebooting the board ...")
        send(link, "reboot")
        try:
            # setup() ends by printing the command list.
            wait_for(link, lambda l: l.startswith("# commands"), BOOT_TIMEOUT_S, echo=True)
        except TimeoutError:
            print("the board did not finish booting within a minute; check with pio device monitor")
            return 1

        send(link, "show")
        try:
            lines = wait_for(link, lambda l: l.startswith("# firmware:"), REPLY_TIMEOUT_S)
        except TimeoutError:
            print("no answer to `show`")
            return 1

    settings = {l.split(":", 1)[0][len("# setting "):]: l.split(":", 1)[1].strip()
                for l in lines if l.startswith("# setting ")}
    print("checking:")
    for _name, key, _limit, secret, value in wanted:
        state = settings.get(key, "missing")
        good = state == "set (hidden)" if secret else state == f'"{value}"'
        ok &= good
        print(f"  {key}: {'ok' if good else 'NOT as expected: ' + state}")
    for l in lines:
        if l.startswith(("# wifi:", "# internet time:", "# firmware:")):
            print(f"  board {l}")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(main())
