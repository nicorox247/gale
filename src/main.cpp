// Weather node: read the BME680 once per period, keep three hours of history,
// and send each reading as one line of JSON over USB serial and, if
// configured, over Wi-Fi to an upload URL (the team's Google Sheet).
// Every minute, midway between readings, it checks GitHub for new firmware.
//
// Serial protocol: data lines start with '{'; diagnostics start with '#'.
// Commands are typed one per line; `?` lists them.

#include <Arduino.h>
#include <Wire.h>

#include <array>
#include <chrono>
#include <ctime>
#include <optional>

#include <wx/backfill.hpp>
#include <wx/command.hpp>
#include <wx/features.hpp>
#include <wx/hal/bme680_sensor.hpp>
#include <wx/hal/esp_clock.hpp>
#include <wx/hal/history_store.hpp>
#include <wx/hal/http_session.hpp>
#include <wx/hal/ota.hpp>
#include <wx/hal/settings.hpp>
#include <wx/hal/watchdog.hpp>
#include <wx/hal/wifi_link.hpp>
#include <wx/mlp.hpp>
#include <wx/reading.hpp>
#include <wx/ring_buffer.hpp>
#include <wx/telemetry.hpp>
#include <wx/zambretti.hpp>

#include "config.hpp"

using namespace std::chrono_literals;
using wx::hal::EspClock;

namespace {

// Loaded once in setup(). Declared before g_wifi, which keeps pointers into
// its buffers: the buffers have static storage, so the pointers stay valid.
wx::hal::DeviceSettings g_settings;

wx::hal::Bme680Sensor g_sensor{Wire};
wx::hal::WifiLink g_wifi{g_settings.wifi_ssid.c_str(), g_settings.wifi_password.c_str()};
wx::StaticRingBuffer<wx::Reading, wx::config::kHistorySlots> g_history;

// Saved to flash every Nth push rather than every push, to limit flash wear.
// A crash or power loss between saves loses at most this many minutes of
// history, which is well within Zambretti's own trend tolerance (hours, not
// minutes). kHistoryMaxAgeS gives the restore-on-boot check some slack beyond
// the save interval itself, for the gap between the last save and the reboot.
constexpr int kHistorySaveEveryNPushes = 10;
constexpr std::int64_t kHistoryMaxAgeS =
    std::chrono::duration_cast<std::chrono::seconds>(wx::config::kSamplePeriod * (kHistorySaveEveryNPushes + 2))
        .count();
int g_pushes_since_history_save = 0;

// Backfill state: hydrate g_history from the receiver's /backfill endpoint on
// boot (or lazily if Wi-Fi/NTP/receiver wasn't ready yet) so Zambretti and MLP
// can forecast immediately without waiting 3-6 h.
constexpr std::chrono::minutes kBackfillRetryPeriod{2};
bool g_history_hydrated = false;
EspClock::time_point g_next_backfill_attempt{};

EspClock::time_point g_next_tick{};
EspClock::time_point g_next_update_check{};
std::optional<EspClock::time_point> g_confirm_deadline;  // set while a new OTA image is unconfirmed
std::uint32_t g_seq = 0;

// One command line being typed. Lines longer than this are discarded whole.
std::array<char, 320> g_line{};
std::size_t g_line_length = 0;
bool g_line_overflow = false;

constexpr wx::hal::FirmwareSource kFirmwareSource{wx::config::kFirmwareVersionUrl, wx::config::kFirmwareImageUrl};

[[nodiscard]] bool wall_clock_synced() noexcept { return std::time(nullptr) > 1'700'000'000; }

// string_view -> printf "%.*s" arguments.
[[nodiscard]] int len(std::string_view s) noexcept { return static_cast<int>(s.size()); }

// IPAddress -> printf arguments, without building an Arduino String (heap).
void print_ip(const char* prefix, const IPAddress& ip) {
    Serial.printf("%s%u.%u.%u.%u\n", prefix, static_cast<unsigned>(ip[0]), static_cast<unsigned>(ip[1]),
                  static_cast<unsigned>(ip[2]), static_cast<unsigned>(ip[3]));
}

void print_help() {
    Serial.println("# commands (type, then Enter):");
    Serial.println("#   r                  read the sensor now (shown, not logged)");
    Serial.println("#   i                  scan the I2C bus");
    Serial.println("#   show               settings, Wi-Fi status, internet time, firmware");
    Serial.println("#   set <key> <value>  store a setting; keys: ssid pass url token; no value clears it");
    Serial.println("#   update             check GitHub for new firmware now");
    Serial.println("#   reboot             restart (settings take effect after a reboot)");
}

void print_banner() {
    Serial.println();
    Serial.println("# wx-node: ESP32-S3 + BME680");
    Serial.printf("# firmware: %.*s\n", len(wx::config::kFirmwareVersion), wx::config::kFirmwareVersion.data());
    Serial.printf("# compiler: GCC %s, __cplusplus = %ld\n", __VERSION__, static_cast<long>(__cplusplus));
    Serial.printf("# chip: %s rev %u, %u cores, %lu MHz\n", ESP.getChipModel(),
                  static_cast<unsigned>(ESP.getChipRevision()), static_cast<unsigned>(ESP.getChipCores()),
                  static_cast<unsigned long>(ESP.getCpuFreqMHz()));
    Serial.printf("# flash: %lu bytes, PSRAM: %lu bytes, free heap: %lu bytes\n",
                  static_cast<unsigned long>(ESP.getFlashChipSize()), static_cast<unsigned long>(ESP.getPsramSize()),
                  static_cast<unsigned long>(ESP.getFreeHeap()));
    Serial.printf("# sample period: %ld s\n", static_cast<long>(wx::config::kSamplePeriod.count()));
}

void scan_i2c() {
    int found = 0;
    for (std::uint8_t addr = 1; addr < 127; ++addr) {
        Wire.beginTransmission(addr);
        if (Wire.endTransmission() == 0) {
            Serial.printf("# i2c: device at 0x%02X\n", static_cast<unsigned>(addr));
            ++found;
        }
    }
    if (found == 0) Serial.println("# i2c: no devices found; check SDA=GPIO8, SCL=GPIO9, 3V3 and GND");
}

void start_network() {
    if (g_settings.wifi_ssid.empty()) {
        Serial.println("# wifi: no network stored; USB serial only (use: set ssid <name>, set pass <password>, reboot)");
        return;
    }
    Serial.printf("# wifi: joining \"%s\"\n", g_settings.wifi_ssid.c_str());
    g_wifi.start();
    configTime(0, 0, "pool.ntp.org", "time.nist.gov");  // UTC; syncs in the background whenever the network is up
    if (!g_wifi.wait_connected(wx::config::kWifiConnectTimeout)) {
        Serial.println("# wifi: not connected yet; will keep retrying in the background");
        return;
    }
    print_ip("# wifi: connected, IP ", WiFi.localIP());

    const auto deadline = EspClock::now() + wx::config::kNtpTimeout;
    while (!wall_clock_synced() && EspClock::now() < deadline) delay(200);
    Serial.println(wall_clock_synced() ? "# ntp: synced" : "# ntp: not synced yet; packets carry t=0 until it is");
}

void upload(std::string_view json) {
    if (g_settings.upload_url.empty() || !g_wifi.connected()) return;
    wx::hal::HttpSession session{g_settings.upload_url.c_str(), wx::config::kHttpTimeout};
    if (!session.is_open()) {
        Serial.println("# upload: could not open session");
        return;
    }
    if (const int status = session.post_json(json); !wx::hal::HttpSession::delivered(status))
        Serial.printf("# upload: POST returned %d\n", status);
}  // ~HttpSession closes the connection here, on every path above

// Hydrates `g_history` with the last kMlpSlots (360) 1-minute readings from
// the receiver's GET /backfill endpoint. Returns true when backfill is done
// (either hydrated or cleanly skipped because the upload URL is not a receiver
// or the receiver had no recent data), false on transient transport/HTTP errors
// so loop() can retry later.
bool try_backfill_history(std::int64_t now_unix_s) {
    if constexpr (!wx::config::kMlpAvailable) {
        return true;
    } else {
        if (g_settings.upload_url.empty()) return true;
        std::array<char, 384> url_buf{};
        const auto url = wx::make_backfill_url(g_settings.upload_url.view(), wx::config::kDeviceId,
                                               wx::config::kMlpSlots, now_unix_s, wx::config::kSamplePeriod.count(),
                                               url_buf);
        if (!url) {
            Serial.println("# history: backfill skipped (upload url is not a receiver)");
            return true;
        }
        if (!g_wifi.connected()) return false;

        // Static staging buffer keeps the 7.2 KB ring buffer off the 8 KB loopTask stack.
        static wx::StaticRingBuffer<wx::Reading, wx::config::kHistorySlots> staging;
        staging.clear();
        std::size_t lines = 0;
        std::size_t valid = 0;

        wx::hal::HttpSession session{url_buf.data(), wx::config::kHttpTimeout};
        if (!session.is_open()) {
            Serial.println("# history: backfill could not open session");
            return false;
        }
        const int status = session.get_lines([&](std::string_view line) {
            if (lines >= wx::config::kMlpSlots) return;
            const auto r = wx::parse_backfill_line(line);
            staging.push(r);
            ++lines;
            if (r) ++valid;
        });

        if (status != 200) {
            Serial.printf("# history: backfill HTTP %d (will retry)\n", status);
            return false;
        }
        if (lines != wx::config::kMlpSlots) {
            Serial.printf("# history: backfill short response (%u of %u lines; will retry)\n",
                          static_cast<unsigned>(lines), static_cast<unsigned>(wx::config::kMlpSlots));
            return false;
        }
        if (valid == 0) {
            Serial.println("# history: backfill had no recent readings; waiting for live history");
            return true;
        }

        g_history = staging;
        Serial.printf("# history: backfilled %u valid of %u slots from receiver\n", static_cast<unsigned>(valid),
                      static_cast<unsigned>(lines));
        return true;
    }
}

// The Zambretti forecast for the reading just pushed, and one '#' line
// saying what it is or what it is still waiting for.
std::optional<wx::ZambrettiForecast> zambretti_now(const std::optional<wx::Reading>& reading, std::int64_t unix_s) {
    if constexpr (!wx::config::kTrendAvailable) {
        Serial.println("# zambretti: off (the history is shorter than 3 h at this sample period)");
        return std::nullopt;
    } else {
        const auto change = wx::pressure_change(g_history, wx::config::kTrendSlots);
        const auto month = wx::month_from_unix(unix_s);
        if (!reading || !change || !month) {
            const auto have = std::chrono::duration_cast<std::chrono::minutes>(
                wx::config::kSamplePeriod * static_cast<long>(g_history.size() - 1));
            const auto need = std::chrono::duration_cast<std::chrono::minutes>(wx::config::kTrendWindow);
            Serial.printf("# zambretti: waiting (%s; history %ld of %ld min)\n",
                          !reading  ? "no reading this minute"
                          : !month  ? "internet time not synced"
                                    : "needs a reading from 3 h ago",
                          static_cast<long>(have.count()), static_cast<long>(need.count()));
            return std::nullopt;
        }
        const wx::Pressure sea_level = wx::to_sea_level(reading->pressure, wx::config::kStationAltitude);
        const wx::PressureTrend trend = wx::classify_trend(*change);
        const wx::ZambrettiForecast z = wx::zambretti(sea_level, trend, *month);
        const auto trend_name = wx::to_string(trend);
        Serial.printf("# zambretti: %c %s%.*s (sea level %.1f hPa, 3 h change %+.1f hPa, %.*s)\n", z.letter,
                      z.exceptional ? "Exceptional weather, " : "", len(z.text), z.text.data(),
                      static_cast<double>(sea_level.value), static_cast<double>(change->value), len(trend_name),
                      trend_name.data());
        return z;
    }
}

// The 6-hour MLP forecast for the reading just pushed.
std::optional<wx::Forecast> mlp_now(std::int64_t unix_s) {
    if constexpr (!wx::config::kMlpAvailable) {
        return std::nullopt;
    } else {
        const auto input = wx::make_forecast_input(g_history, wx::config::kStationAltitude, wx::config::kTrendSlots,
                                                   wx::config::kMlpSlots, unix_s);
        if (!input) {
            const auto have = std::chrono::duration_cast<std::chrono::minutes>(
                wx::config::kSamplePeriod * static_cast<long>(g_history.size() - 1));
            const auto need = std::chrono::duration_cast<std::chrono::minutes>(wx::config::kMlpWindow);
            Serial.printf("# mlp: waiting (history %ld of %ld min)\n", static_cast<long>(have.count()),
                          static_cast<long>(need.count()));
            return std::nullopt;
        }
        static constexpr wx::Mlp32 kMlp = wx::make_mlp32();
        const wx::Forecast f = kMlp.predict(*input);
        Serial.printf("# mlp: rain %.1f%%, 6h temp %.2f degC, 6h pres %.2f hPa\n",
                      static_cast<double>(f.rain_prob * 100.0f), static_cast<double>(f.temp_6h.value),
                      static_cast<double>(f.pressure_6h.value));
        return f;
    }
}

void sample_once() {
    const auto result = g_sensor.read();
    const std::optional<wx::Reading> reading = result ? std::optional<wx::Reading>{*result} : std::nullopt;
    const std::int64_t unix_s = wall_clock_synced() ? static_cast<std::int64_t>(std::time(nullptr)) : 0;

    // Lazy backfill retry: if boot-time backfill couldn't run yet (e.g. Wi-Fi,
    // NTP, or receiver was still coming up), hydrate right before pushing the
    // current reading so slot 0 stays aligned with `unix_s`.
    if (!g_history_hydrated && g_history.size() < wx::config::kMlpSlots && unix_s > 0 && g_wifi.connected() &&
        EspClock::now() >= g_next_backfill_attempt) {
        g_next_backfill_attempt = EspClock::now() + kBackfillRetryPeriod;
        if (try_backfill_history(unix_s)) g_history_hydrated = true;
    }

    g_history.push(reading);

    // unix_s > 0 means the clock is synced: a snapshot timestamped 0 could
    // never pass the staleness check on restore, so saving one would be
    // pointless flash wear.
    if (unix_s > 0 && ++g_pushes_since_history_save >= kHistorySaveEveryNPushes) {
        g_pushes_since_history_save = 0;
        if (!wx::hal::save_history(&g_history, sizeof(g_history), unix_s)) Serial.println("# history: save failed");
    }

    const wx::Packet packet{
        .firmware = wx::config::kFirmwareVersion,
        .seq = g_seq++,
        .unix_s = unix_s,
        .uptime_ms = std::chrono::duration_cast<std::chrono::milliseconds>(EspClock::now().time_since_epoch()).count(),
        .result = result,
        .zambretti = zambretti_now(reading, unix_s),
        .forecast = mlp_now(unix_s),
    };

    std::array<char, 512> buffer{};
    const auto json = wx::to_json(packet, wx::config::kDeviceId, buffer);
    if (!json) {
        Serial.println("# telemetry: packet did not fit the buffer");
        return;
    }
    Serial.write(reinterpret_cast<const std::uint8_t*>(json->data()), json->size());
    Serial.write('\n');
    upload(*json);

    if (!result) Serial.printf("# sensor: %s\n", wx::to_string(result.error()).data());
}

// An on-demand reading for a person at the terminal. It is printed as a '#'
// diagnostic line and is NOT pushed into the history or counted in seq: the
// dataset and the features stay on the fixed one-reading-per-period grid.
void report_now() {
    if (!g_sensor.ready()) {
        if (const auto addr = g_sensor.begin()) Serial.printf("# bme680: ready at 0x%02X\n", static_cast<unsigned>(*addr));
    }
    const auto result = g_sensor.read();
    if (!result) {
        Serial.printf("# now: sensor %s\n", wx::to_string(result.error()).data());
        return;
    }
    const wx::Reading& r = *result;
    Serial.printf("# now: %.2f degC, %.2f %%RH, %.4f hPa, %.2f kohm\n", static_cast<double>(r.temperature.value),
                  static_cast<double>(r.humidity.value), static_cast<double>(r.pressure.value),
                  static_cast<double>(r.gas.value));
}

void check_for_update(bool install_rejected) {
    if (g_settings.github_token.empty()) {
        if (install_rejected) Serial.println("# update: no GitHub token stored (set token <token>, reboot)");
        return;
    }
    if (!g_wifi.connected()) {
        if (install_rejected) Serial.println("# update: Wi-Fi not connected");
        return;
    }
    // Routine checks run every minute and stay quiet unless something happens.
    const bool verbose = install_rejected;
    if (verbose) Serial.println("# update: checking GitHub (if there is new firmware, it installs and reboots)");
    const auto outcome = wx::hal::update_from_github(kFirmwareSource, wx::config::kFirmwareVersion,
                                                     g_settings.github_token.view(), wx::config::kHttpTimeout,
                                                     install_rejected);
    // Reaching this line means nothing was installed.
    if (verbose || outcome.result != wx::hal::UpdateResult::UpToDate) {
        const auto result = wx::hal::to_string(outcome.result);
        const auto remote = outcome.remote_version.view();
        Serial.printf("# update: %.*s (running %.*s, GitHub has %.*s, detail %d)\n", len(result), result.data(),
                      len(wx::config::kFirmwareVersion), wx::config::kFirmwareVersion.data(), len(remote),
                      remote.data(), outcome.detail);
    }

    if (g_confirm_deadline && wx::hal::reached_github(outcome.result)) {
        wx::hal::confirm_image();
        g_confirm_deadline.reset();
        Serial.println("# update: this firmware reached GitHub; confirmed, it will not be rolled back");
    }
}

void show_status() {
    // Settings as saved in flash right now (read fresh, so a `set` shows up
    // immediately), marked if they differ from the ones in use since boot.
    const auto saved = wx::hal::load_settings();
    for (const wx::SettingKey k : wx::kAllSettingKeys) {
        const auto name = wx::to_string(k);
        const char* pending = saved.value(k) != g_settings.value(k) ? " (reboot to apply)" : "";
        if (!saved.is_set(k))
            Serial.printf("# setting %.*s: not set%s\n", len(name), name.data(), pending);
        else if (wx::is_secret(k))
            Serial.printf("# setting %.*s: set (hidden)%s\n", len(name), name.data(), pending);
        else
            Serial.printf("# setting %.*s: \"%.*s\"%s\n", len(name), name.data(), len(saved.value(k)),
                          saved.value(k).data(), pending);
    }

    // The live link, as the Wi-Fi driver sees it now.
    if (g_settings.wifi_ssid.empty()) {
        Serial.println("# wifi: no network in use");
    } else if (g_wifi.connected()) {
        const int rssi = WiFi.RSSI();
        const char* quality = rssi >= -60 ? "good" : rssi >= -70 ? "fair" : "weak";
        Serial.printf("# wifi: connected to \"%s\", signal %d dBm (%s)\n", g_settings.wifi_ssid.c_str(), rssi, quality);
        print_ip("# wifi: IP ", WiFi.localIP());
    } else {
        const auto status = wx::hal::WifiLink::status_text();
        Serial.printf("# wifi: %.*s (network \"%s\")\n", len(status), status.data(), g_settings.wifi_ssid.c_str());
    }
    Serial.println(wall_clock_synced() ? "# internet time: synced" : "# internet time: not synced (t=0 in readings)");

    const auto rejected = wx::hal::load_rejected_version();
    Serial.printf("# firmware: %.*s%s; rolled-back version: %s\n", len(wx::config::kFirmwareVersion),
                  wx::config::kFirmwareVersion.data(), g_confirm_deadline ? " (new, not yet confirmed)" : "",
                  rejected.empty() ? "none" : rejected.c_str());
}

void store_setting(wx::SettingKey key, std::string_view value) {
    const auto name = wx::to_string(key);
    switch (wx::hal::save_setting(key, value)) {
        case wx::hal::SaveResult::Saved:
            if (wx::is_secret(key))
                Serial.printf("# saved %.*s (hidden); reboot to apply\n", len(name), name.data());
            else
                Serial.printf("# saved %.*s = %.*s; reboot to apply\n", len(name), name.data(), len(value), value.data());
            break;
        case wx::hal::SaveResult::Cleared: Serial.printf("# cleared %.*s; reboot to apply\n", len(name), name.data()); break;
        case wx::hal::SaveResult::TooLong: Serial.printf("# not saved: %.*s is too long\n", len(name), name.data()); break;
        case wx::hal::SaveResult::StorageError: Serial.println("# not saved: flash storage error"); break;
    }
}

void run_command(const wx::Command& command) {
    switch (command.kind) {
        case wx::CommandKind::Empty: break;
        case wx::CommandKind::ReadNow: report_now(); break;
        case wx::CommandKind::ScanI2c: scan_i2c(); break;
        case wx::CommandKind::Show: show_status(); break;
        case wx::CommandKind::Set:
            if (command.key) store_setting(*command.key, command.value);
            break;
        case wx::CommandKind::UpdateNow: check_for_update(true); break;
        case wx::CommandKind::Reboot:
            Serial.println("# rebooting");
            Serial.flush();
            ESP.restart();
            break;
        case wx::CommandKind::Help: print_help(); break;
        case wx::CommandKind::Invalid: Serial.println("# unknown command; type ? for the list"); break;
    }
}

// Collects typed characters into a line and runs it on Enter. Never blocks:
// reads only what has already arrived.
void handle_serial() {
    while (Serial.available() > 0) {
        const int ch = Serial.read();
        if (ch == '\n' || ch == '\r') {
            if (g_line_overflow)
                Serial.println("# command too long; ignored");
            else
                run_command(wx::parse_command({g_line.data(), g_line_length}));
            g_line_length = 0;
            g_line_overflow = false;
        } else if (g_line_length < g_line.size()) {
            g_line[g_line_length++] = static_cast<char>(ch);
        } else {
            g_line_overflow = true;
        }
    }
}

}  // namespace

void setup() {
    Serial.begin(115200);
    const auto serial_deadline = EspClock::now() + 2s;
    while (!Serial && EspClock::now() < serial_deadline) delay(10);

    g_settings = wx::hal::load_settings();
    print_banner();

    Wire.begin(wx::config::kSdaPin, wx::config::kSclPin);
    scan_i2c();
    if (const auto addr = g_sensor.begin()) {
        Serial.printf("# bme680: ready at 0x%02X\n", static_cast<unsigned>(*addr));
    } else {
        Serial.println("# bme680: not found; will retry every sample");
    }

    start_network();

    if (wall_clock_synced()) {
        const auto now_unix = static_cast<std::int64_t>(std::time(nullptr));
        if (wx::hal::load_history(&g_history, sizeof(g_history), now_unix, kHistoryMaxAgeS)) {
            Serial.printf("# history: restored %u of %u slots\n", static_cast<unsigned>(g_history.size()),
                          static_cast<unsigned>(g_history.capacity()));
            if (g_history.size() >= wx::config::kMlpSlots) g_history_hydrated = true;
        } else {
            Serial.println("# history: no usable snapshot; starting fresh");
        }
        if (!g_history_hydrated && g_wifi.connected()) {
            g_next_backfill_attempt = EspClock::now() + kBackfillRetryPeriod;
            if (try_backfill_history(now_unix)) g_history_hydrated = true;
        }
    } else {
        Serial.println("# history: clock not synced; will backfill once synced");
    }

    const auto now = EspClock::now();
    if (wx::hal::awaiting_confirmation()) {
        g_confirm_deadline = now + wx::config::kNewImageHealthDeadline;
        Serial.println("# update: new firmware; it must reach GitHub soon or it will be rolled back");
    }
    g_next_update_check = now + wx::config::kFirstUpdateCheck;
    if (!wx::hal::arm_loop_watchdog(wx::config::kLoopWatchdogTimeout)) Serial.println("# watchdog: could not arm");
    print_help();
    g_next_tick = now;
}

void loop() {
    handle_serial();
    const auto now = EspClock::now();

    // Sampling first, so update checks never delay a scheduled reading.
    if (now >= g_next_tick) {
        // Fixed grid: the next tick is one period after the *scheduled* tick,
        // not after now, so small delays do not accumulate into drift. If we
        // fell more than a period behind (e.g. a long Wi-Fi stall), restart
        // the grid.
        g_next_tick += wx::config::kSamplePeriod;
        if (now - g_next_tick > wx::config::kSamplePeriod) g_next_tick = now + wx::config::kSamplePeriod;

        if (!g_sensor.ready()) (void)g_sensor.begin();  // re-probe after a loose wire
        sample_once();
        return;
    }

    if (g_confirm_deadline && now >= *g_confirm_deadline) {
        Serial.println("# update: new firmware never reached GitHub; rolling back to the previous version");
        Serial.flush();
        wx::hal::reject_image(wx::config::kFirmwareVersion);
        g_confirm_deadline.reset();  // only reached if there was nothing to roll back to
    }

    if (now >= g_next_update_check) {
        // Fixed grid, like the samples: keeps checks midway between readings.
        g_next_update_check += wx::config::kUpdateCheckPeriod;
        if (g_next_update_check <= now) g_next_update_check = now + wx::config::kUpdateCheckPeriod;
        check_for_update(false);
        return;
    }

    delay(5);
}
