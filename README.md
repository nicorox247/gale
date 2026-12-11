# wx-nowcaster

An ESP32-S3 reads a BME680 once a minute and streams each reading as one line
of JSON over USB and, optionally, Wi-Fi. This is the logging stage of the
Design Using C++ weather-nowcaster project.

**The deployed board** runs on wall power on a house Wi-Fi network, posts
every reading to a public receiver (`server/receiver.py`, hosted on Render,
backed by Supabase Postgres), and installs new firmware from GitHub on its
own after each push to `main`. No laptop needs to be on or nearby. Live
readings and device health: [the dashboard](https://gale-sigma.vercel.app).
Setup and day-to-day use: [tools/README.md](tools/README.md).

## Documentation

This project's docs follow the Tutorial / Design documentation / Manual
split:

- **Tutorial (how):** this file — build, flash, run, provision.
- **Design documentation (why):** [`DECISIONS.md`](DECISIONS.md) (every
  choice with a real alternative, with evidence) and
  [`docs/how-it-works.md`](docs/how-it-works.md) (architecture overview).
  Measurement evidence backing those decisions lives in
  [`docs/MEASUREMENTS.md`](docs/MEASUREMENTS.md) and `results/`.
- **Manual (what):** a generated reference for every public type and
  function in `lib/core/src/wx/` (the hardware-independent, modern-C++
  layer). Build it with `doxygen Doxyfile` (requires Doxygen and Graphviz;
  `brew install doxygen graphviz` on macOS) and open
  `docs/manual/html/index.html`. Not checked in — regenerate it from the
  doc comments whenever you want it.

## Quick start (about 10 minutes)

1. **Install PlatformIO.** The VS Code extension, or `pipx install platformio`.
2. **Wire the sensor.**

   | BME680 | ESP32-S3 |
   | --- | --- |
   | VCC | 3V3 |
   | GND | GND |
   | SCL | GPIO 9 |
   | SDA | GPIO 8 |
   | CS, SDO | leave unconnected |

   Do not use GPIO 35, 36 or 37: the octal PSRAM owns them.
3. **Plug in the USB-C port wired to the USB-serial chip** (often labelled COM
   or UART; the other port is the chip's native USB).
4. **Build, flash and watch.** From this folder:

   ```sh
   pio run -t upload
   pio device monitor
   ```

   The first build downloads the toolchain and takes a few minutes. Expected
   output:

   ```text
   # wx-node: ESP32-S3 + BME680
   # firmware: dev
   # compiler: GCC 15.2.0, __cplusplus = 202400
   # chip: ESP32-S3 rev ..., 2 cores, 240 MHz
   # flash: 16777216 bytes, PSRAM: 8388608 bytes, free heap: ...
   # i2c: device at 0x77
   # bme680: ready at 0x77
   # wifi: no network stored; USB serial only (...)
   {"device":"wx-node-01","fw":"dev","seq":0,"t":0,"uptime_ms":2650,"ok":true,"temp_c":22.41,...}
   ```

   Lines starting with `{` are readings; lines starting with `#` are diagnostics.

   **Commands.** Type a command and press Enter (in the monitor or the serial
   logger): `r` reads the sensor now, `i` scans I2C, `show` lists stored
   settings, `set <key> <value>` stores Wi-Fi and upload settings, `?` lists
   everything. On-demand readings print as `# now: ...` lines; they are not
   logged and do not affect the once-per-period schedule or `seq`.

## Logging

**Over USB (no Wi-Fi needed).** Close the monitor, then:

```sh
pip install -r server/requirements.txt
caffeinate -i python server/serial_logger.py
```

Readings go to `data/serial.jsonl`. The logger reconnects if the board is
unplugged and plugged back in.

**Over Wi-Fi, to the public receiver (no laptop needed).** This is what the
deployed board uses. Store the network and the receiver's URL on the board
(once; they survive reflashing) — easiest with `tools/provision.py`
(`tools/README.md`), or by hand:

```text
set ssid <network>
set pass <password>
set url https://<your-receiver>.onrender.com/ingest
reboot
```

The receiver itself (`server/receiver.py`) runs continuously on Render, not
on anyone's laptop — see `render.yaml` for the Blueprint, and set
`DATABASE_URL` (a Supabase project's connection string) and `CORS_ORIGINS`
(the dashboard's origin, once it's deployed) in the service's Environment
tab. Readings go into the `readings` table in Postgres (created
automatically on first run); open `https://<your-receiver>.onrender.com/latest`
to check, or the dashboard for charts.

**Over Wi-Fi, to a Mac on the same network (local testing).** Same as
above, but point `url` at a laptop instead and run the receiver locally:

```text
set url http://<mac-ip>:8000/ingest
```

```sh
export DATABASE_URL=postgresql://...   # a Supabase project's connection string
caffeinate -i uvicorn server.receiver:app --host 0.0.0.0 --port 8000
```

Find the Mac's IP with `ipconfig getifaddr en0`. With Wi-Fi on, packets also
carry NTP time in `t`; over USB only, `t` stays 0 and the receiver's
`received_at` is the timestamp.

## Other commands

| Command | What it does |
| --- | --- |
| `pio test -e native` | Host tests for `lib/core` (no board needed) |
| `pio run -e esp32s3-demo -t upload` | Same firmware, one reading every 5 s, for the live demo |
| `pio run -v` | Verbose build: shows the exact compiler flags |
| `python train/train.py` | Trains the live MLP-32 forecaster (see `DECISIONS.md`) |
| `python results/plot_charts.py` | Regenerates Charts A-D from `results/*.csv` |

## Layout

| Path | Contents |
| --- | --- |
| `lib/core/` | Hardware-independent C++: units, ring buffer, reading, telemetry, command parsing, fixed-size text. Builds and tests on a laptop. |
| `lib/hal/` | The only code that touches Arduino/ESP-IDF: sensor, Wi-Fi, HTTPS session, clock, stored settings, OTA updates, watchdog. |
| `src/main.cpp` | Setup and the sampling loop. |
| `include/` | `config.hpp`: pins, timings, update URLs. No secrets: those are stored on the board. |
| `tools/` | Remote pipeline: Google Sheet receiver and setup guide. |
| `train/` | Offline training for the live MLP-32 forecaster: pulls KNYC ASOS history, trains the model `lib/core/src/wx/mlp.hpp` runs on-chip, and writes the result to `weights.hpp`. |
| `bench/` | C++ vs. Python/PyTorch and optimization-ladder benchmarks (Charts B-D); never built by CI. |
| `ml/` | Orphaned: an earlier from-scratch NN forecaster, superseded by `train/`'s MLP-32 above and not wired into `main.cpp`. Kept pending a decision on whether to remove it. |
| `.github/workflows/` | CI: host tests, firmware build, publish for over-the-air updates. |
| `test/` | Host tests: compile-time checks and doctest cases. |
| `server/` | Mac side: serial logger and Wi-Fi receiver. |
| `dashboard/` | React dashboard for the Wi-Fi receiver: live charts and device health. See [dashboard/README.md](dashboard/README.md). |

## Troubleshooting

| Symptom | Likely cause |
| --- | --- |
| No output in the monitor | Wrong USB-C port; try the other one, then press RST |
| Board reboots in a loop at startup | Memory settings: the N16R8 needs `memory_type = qio_opi` (already set) |
| `i2c: no devices found` | SDA/SCL swapped, sensor not on 3V3/GND, or a loose jumper |
| `wifi: not connected` | The S3 only joins 2.4 GHz networks; eduroam (WPA2-Enterprise) is not supported, so use home Wi-Fi or a hotspot |
| `upload: POST returned -1` | Wrong URL (`show`, then `set url ...`), receiver not running, or the macOS firewall blocked it |
| `upload: POST returned 404` | The board's stored `url` doesn't point at `/ingest` on a running receiver — check `show`, and that nothing stale got resent (see below) |
| Dashboard briefly says the receiver is unreachable after it's been idle | Render's free tier spins a service down after inactivity; the first request wakes it and can take ~30-60s |
| Dashboard says the receiver is unreachable but `curl .../health` works fine | An ad/tracker blocker (Brave Shields, uBlock, etc.) may be blocking the browser's cross-origin request; try disabling it for the dashboard's origin |
| `tools/provision.py` reverted a setting you didn't mean to touch | It resends every value currently in `.env` on each run, not just the one you changed — keep `.env` in sync with what the board should actually have before running it |
| `Resource busy` from the logger | `pio device monitor` still has the port open |
