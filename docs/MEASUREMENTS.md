# Measurements

Every number here comes from a command run against this repo. Each entry says
what was measured, how, and on what. Numbers not yet measured are marked
**pending**. Never fill one in by estimate.

## 1. Toolchain (measured 2026-12-04, build host: macOS 15 / Apple Silicon)

Read from `pio run -e esp32s3` and `pio run -e esp32s3-demo -v` output.

| Item | Value |
| --- | --- |
| PlatformIO Core | 6.2.0 |
| Platform | pioarduino Espressif 32 61.4.0 ("stable" URL) |
| Arduino-ESP32 core | `framework-arduinoespressif32` 4.0.0 |
| ESP-IDF libraries | `framework-arduinoespressif32-libs` 6.1.1 |
| Compiler | `xtensa-esp-elf-g++` (crosstool-NG esp-15.2.0_20251204) 15.2.0 |
| C++ standard for project code | `-std=gnu++26` only (`-std=gnu++2a` removed by `build_unflags`) |
| Exceptions / RTTI | `-fexceptions` / `-fno-rtti` |
| Memory variant | `qio_opi` (quad flash, octal PSRAM), `-DBOARD_HAS_PSRAM` |

## 2. Firmware size (measured 2026-12-04, PlatformIO size report)

Static RAM is out of 327,680 bytes; flash is out of the 6,553,600-byte app
partition in `default_16MB.csv`.

| Build | Static RAM | Flash | Warnings from our code |
| --- | --- | --- | --- |
| `esp32s3`, no `secrets.h` (USB only) | 33,980 B (10.4%) | 441,329 B (6.7%) | 0 (only the intended `#warning` about missing `secrets.h`) |
| `esp32s3-demo`, no `secrets.h` | 33,980 B (10.4%) | 441,329 B (6.7%) | 0 (same) |
| `esp32s3`, with `secrets.h` (Wi-Fi + HTTP) | 54,252 B (16.6%) | 1,155,800 B (17.6%) | 0 |

The Wi-Fi stack and HTTP client account for 20,272 B of static RAM and
714,471 B of flash.

Those three rows were measured on commit `700d5a5` (Wi-Fi settings compiled
in from `secrets.h`). Since the remote pipeline, settings live on the board
and there is a single build:

| Build (measured 2026-12-04) | Static RAM | Flash | `firmware.bin` (OTA image) | Warnings from our code |
| --- | --- | --- | --- | --- |
| `esp32s3`: Wi-Fi, HTTPS uploads, OTA, watchdog | 55,356 B (16.9%) | 1,239,016 B (18.9%) | 1,250,240 B (19.1% of a 6,553,600 B OTA slot) | 0, also with `-Wconversion -Wsign-conversion -Wshadow -Wdouble-promotion` |

## 3. Host tests (measured 2026-12-04)

`pio test -e native` with Apple clang 16.0.0 (libc++), flags
`-std=c++23 -Wall -Wextra -Wpedantic -Wconversion -Wsign-conversion -Wshadow
-Wdouble-promotion -Werror`: 5 test cases, 12 assertions, all pass, plus the
`static_assert` and concept-based negative tests checked at compile time.

## 4. On the board (pending: needs the board plugged in)

Copy these from the startup banner in `pio device monitor`.

| Item | Value |
| --- | --- |
| `# compiler:` line (GCC version, `__cplusplus`) | **pending** |
| `# chip:` line (model, revision, cores, MHz) | **pending** |
| Flash size reported by `ESP.getFlashChipSize()` | **pending** |
| PSRAM size reported by `ESP.getPsramSize()` | **pending** |
| Free heap after boot | **pending** |
| BME680 I2C address (0x76 or 0x77) | **pending** |
