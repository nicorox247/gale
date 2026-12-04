// Weather node: read the BME680 once per period, keep three hours of history,
// and send each reading as one line of JSON over USB serial and, if
// configured, over Wi-Fi to the Mac.
//
// Serial protocol: data lines start with '{'; diagnostics start with '#'.

#include <Arduino.h>
#include <HTTPClient.h>
#include <Wire.h>

#include <array>
#include <chrono>
#include <ctime>
#include <optional>

#include <wx/hal/bme680_sensor.hpp>
#include <wx/hal/esp_clock.hpp>
#include <wx/hal/http_session.hpp>
#include <wx/hal/wifi_link.hpp>
#include <wx/reading.hpp>
#include <wx/ring_buffer.hpp>
#include <wx/telemetry.hpp>

#include "config.hpp"

using namespace std::chrono_literals;
using wx::hal::EspClock;

namespace {

wx::hal::Bme680Sensor g_sensor{Wire};
wx::hal::WifiLink g_wifi{wx::secrets::kWifiSsid, wx::secrets::kWifiPassword};
wx::StaticRingBuffer<wx::Reading, wx::config::kHistorySlots> g_history;
HTTPClient g_http;

EspClock::time_point g_next_tick{};
std::uint32_t g_seq = 0;

[[nodiscard]] bool wall_clock_synced() noexcept { return std::time(nullptr) > 1'700'000'000; }

void print_banner() {
    Serial.println();
    Serial.println("# wx-node: ESP32-S3 + BME680");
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

void print_help() { Serial.println("# commands: r = read the sensor now, i = scan I2C, ? = this help"); }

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

// Single-key commands typed in `pio device monitor` or forwarded by the serial
// logger. Never blocks: reads only what has already arrived.
void handle_commands() {
    while (Serial.available() > 0) {
        switch (Serial.read()) {
            case 'r': report_now(); break;
            case 'i': scan_i2c(); break;
            case '\r':
            case '\n':
            case ' ': break;
            default: print_help(); break;
        }
    }
}

void start_network() {
    if constexpr (!wx::config::wifi_enabled()) {
        Serial.println("# wifi: disabled (no include/secrets.h); USB serial only");
        return;
    }
    Serial.printf("# wifi: joining \"%s\"\n", wx::secrets::kWifiSsid);
    g_wifi.start();
    if (!g_wifi.wait_connected(wx::config::kWifiConnectTimeout)) {
        Serial.println("# wifi: not connected yet; will keep retrying in the background");
        return;
    }
    Serial.printf("# wifi: connected, IP %s\n", WiFi.localIP().toString().c_str());

    configTime(0, 0, "pool.ntp.org", "time.nist.gov");  // UTC
    const auto deadline = EspClock::now() + wx::config::kNtpTimeout;
    while (!wall_clock_synced() && EspClock::now() < deadline) delay(200);
    Serial.println(wall_clock_synced() ? "# ntp: synced" : "# ntp: not synced yet; packets carry t=0 until it is");
}

void send_over_wifi(std::string_view json) {
    if constexpr (!wx::config::receiver_enabled()) return;
    if (!g_wifi.connected()) return;
    wx::hal::HttpSession session{g_http, wx::secrets::kReceiverUrl, wx::config::kHttpTimeout};
    if (!session.is_open()) {
        Serial.println("# http: could not open session");
        return;
    }
    if (const int status = session.post(json); status != 200) Serial.printf("# http: POST returned %d\n", status);
}  // ~HttpSession closes the connection here, on every path above

void sample_once() {
    const auto result = g_sensor.read();
    g_history.push(result ? std::optional<wx::Reading>{*result} : std::nullopt);

    const wx::Packet packet{
        .seq = g_seq++,
        .unix_s = wall_clock_synced() ? static_cast<std::int64_t>(std::time(nullptr)) : 0,
        .uptime_ms = std::chrono::duration_cast<std::chrono::milliseconds>(EspClock::now().time_since_epoch()).count(),
        .result = result,
    };

    std::array<char, 384> buffer{};
    const auto json = wx::to_json(packet, wx::config::kDeviceId, buffer);
    if (!json) {
        Serial.println("# telemetry: packet did not fit the buffer");
        return;
    }
    Serial.write(reinterpret_cast<const std::uint8_t*>(json->data()), json->size());
    Serial.write('\n');
    send_over_wifi(*json);

    if (!result) Serial.printf("# sensor: %s\n", wx::to_string(result.error()).data());
}

}  // namespace

void setup() {
    Serial.begin(115200);
    const auto serial_deadline = EspClock::now() + 2s;
    while (!Serial && EspClock::now() < serial_deadline) delay(10);

    print_banner();

    Wire.begin(wx::config::kSdaPin, wx::config::kSclPin);
    scan_i2c();
    if (const auto addr = g_sensor.begin()) {
        Serial.printf("# bme680: ready at 0x%02X\n", static_cast<unsigned>(*addr));
    } else {
        Serial.println("# bme680: not found; will retry every sample");
    }

    start_network();
    print_help();
    g_next_tick = EspClock::now();
}

void loop() {
    handle_commands();

    const auto now = EspClock::now();
    if (now < g_next_tick) {
        delay(5);
        return;
    }

    // Fixed grid: the next tick is one period after the *scheduled* tick, not
    // after now, so small delays do not accumulate into drift. If we fell more
    // than a period behind (e.g. a long Wi-Fi stall), restart the grid.
    g_next_tick += wx::config::kSamplePeriod;
    if (now - g_next_tick > wx::config::kSamplePeriod) g_next_tick = now + wx::config::kSamplePeriod;

    if (!g_sensor.ready()) (void)g_sensor.begin();  // re-probe after a loose wire
    sample_once();
}
