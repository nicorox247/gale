# wx-nowcaster

An ESP32-S3 reads a BME680 once a minute and streams each reading as one line
of JSON over USB and, optionally, Wi-Fi. This is the logging stage of the
Design Using C++ weather-nowcaster project.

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
   # compiler: GCC 15.2.0, __cplusplus = 202400
   # chip: ESP32-S3 rev ..., 2 cores, 240 MHz
   # flash: 16777216 bytes, PSRAM: 8388608 bytes, free heap: ...
   # i2c: device at 0x77
   # bme680: ready at 0x77
   # wifi: disabled (no include/secrets.h); USB serial only
   {"device":"wx-node-01","seq":0,"t":0,"uptime_ms":2650,"ok":true,"temp_c":22.41,...}
   ```

   Lines starting with `{` are readings; lines starting with `#` are diagnostics.

   **On-demand readings.** Type a key in the monitor: `r` reads the sensor now,
   `i` scans I2C, `?` lists commands. In the serial logger, type the key and
   press Enter. On-demand readings print as `# now: ...` lines; they are not
   logged and do not affect the once-per-period schedule or `seq`.

## Logging

**Over USB (no Wi-Fi needed).** Close the monitor, then:

```sh
pip install -r server/requirements.txt
caffeinate -i python server/serial_logger.py
```

Readings go to `data/serial.jsonl`. The logger reconnects if the board is
unplugged and plugged back in.

**Over Wi-Fi.**

```sh
cp include/secrets.example.h include/secrets.h   # then edit: SSID, password, Mac IP
pio run -t upload
caffeinate -i uvicorn server.receiver:app --host 0.0.0.0 --port 8000
```

Find the Mac's IP with `ipconfig getifaddr en0`. Readings go to
`data/wifi.jsonl`; open `http://localhost:8000/latest` to check. With Wi-Fi
on, packets also carry NTP time in `t`; over USB only, `t` stays 0 and the
logger's `received_at` is the timestamp.

## Other commands

| Command | What it does |
| --- | --- |
| `pio test -e native` | Host tests for `lib/core` (no board needed) |
| `pio run -e esp32s3-demo -t upload` | Same firmware, one reading every 5 s, for the live demo |
| `pio run -v` | Verbose build: shows the exact compiler flags |

## Layout

| Path | Contents |
| --- | --- |
| `lib/core/` | Hardware-independent C++: units, ring buffer, reading, telemetry. Builds and tests on a laptop. |
| `lib/hal/` | The only code that touches Arduino: sensor, Wi-Fi, HTTP session, clock. |
| `src/main.cpp` | Setup and the sampling loop. |
| `include/` | `config.hpp`; `secrets.h` (yours, git-ignored). |
| `test/` | Host tests: compile-time checks and doctest cases. |
| `server/` | Mac side: serial logger and Wi-Fi receiver. |

## Troubleshooting

| Symptom | Likely cause |
| --- | --- |
| No output in the monitor | Wrong USB-C port; try the other one, then press RST |
| Board reboots in a loop at startup | Memory settings: the N16R8 needs `memory_type = qio_opi` (already set) |
| `i2c: no devices found` | SDA/SCL swapped, sensor not on 3V3/GND, or a loose jumper |
| `wifi: not connected` | The S3 only joins 2.4 GHz networks; eduroam (WPA2-Enterprise) is not supported, so use home Wi-Fi or a hotspot |
| `http: POST returned -1` | Wrong Mac IP in `secrets.h`, receiver not running, or the macOS firewall blocked it |
| `Resource busy` from the logger | `pio device monitor` still has the port open |
