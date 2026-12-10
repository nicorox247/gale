// Build-time configuration.
//
// Nothing secret lives here or anywhere in the firmware image: the image is
// built by GitHub Actions and downloaded by the board, so the Wi-Fi password,
// upload URL and GitHub token are stored on the board itself (NVS), entered
// once over USB with `set <key> <value>`. See tools/README.md.
#pragma once

#include <chrono>
#include <cstddef>
#include <string_view>

#include <wx/units.hpp>

#ifndef WX_SAMPLE_SECONDS
#define WX_SAMPLE_SECONDS 60
#endif

// CI passes the short git commit as a bare token, -DWX_FW_VERSION_ID=abc1234
// (no quotes: shell quoting of string macros differs between build hosts).
#define WX_STRINGIFY_IMPL(x) #x
#define WX_STRINGIFY(x) WX_STRINGIFY_IMPL(x)

namespace wx::config {

#ifdef WX_FW_VERSION_ID
inline constexpr std::string_view kFirmwareVersion = WX_STRINGIFY(WX_FW_VERSION_ID);
#else
inline constexpr std::string_view kFirmwareVersion = "dev";  // a local build
#endif
static_assert(!kFirmwareVersion.empty() && kFirmwareVersion.size() <= 40, "version must be a short commit id");

inline constexpr std::string_view kDeviceId = "wx-node-01";

// I2C on the ESP32-S3 dev board. GPIO 35-37 are taken by the octal PSRAM.
inline constexpr int kSdaPin = 8;
inline constexpr int kSclPin = 9;

inline constexpr std::chrono::seconds kSamplePeriod{WX_SAMPLE_SECONDS};
static_assert(kSamplePeriod >= std::chrono::seconds{1}, "sample period must be at least 1 s");

// 6 hours of history plus the current sample, at the 60 s cadence.
// Required by the MLP's 6 h pressure trend (DECISIONS.md D-004).
inline constexpr std::size_t kHistorySlots = 361;

// ---------------------------------------------------------------- Forecasters (Zambretti + MLP)
// Elevation of the board at Broadway & W 113th St, Morningside Heights, NYC
// (~35-40 m / 115-130 ft above sea level; DECISIONS.md D-009).
using namespace wx::literals;  // unit literals such as 37.5_m, within wx::config only
inline constexpr Altitude kStationAltitude = 37.5_m;

// The trend Zambretti uses: pressure change over 3 hours, in samples.
inline constexpr std::chrono::hours kTrendWindow{3};
inline constexpr std::size_t kTrendSlots = static_cast<std::size_t>(kTrendWindow / kSamplePeriod);
// With the 5 s demo period, 3 hours needs more slots than the history holds;
// the forecast then simply stays empty.
inline constexpr bool kTrendAvailable = kTrendSlots < kHistorySlots;

// The 6-hour history window required by the MLP forecaster.
inline constexpr std::chrono::hours kMlpWindow{6};
inline constexpr std::size_t kMlpSlots = static_cast<std::size_t>(kMlpWindow / kSamplePeriod);
inline constexpr bool kMlpAvailable = kMlpSlots < kHistorySlots;

inline constexpr std::chrono::milliseconds kWifiConnectTimeout{15'000};
inline constexpr std::chrono::milliseconds kHttpTimeout{10'000};  // a TLS handshake alone can take seconds
inline constexpr std::chrono::milliseconds kNtpTimeout{10'000};

// loop() must come back within this time or the board resets. Longer than
// any single blocking step (an HTTP request's timeouts, one download chunk).
inline constexpr std::chrono::seconds kLoopWatchdogTimeout{60};
static_assert(kLoopWatchdogTimeout > 3 * kHttpTimeout, "connect + send + receive must fit");

// ---------------------------------------------------------------- over-the-air updates
// CI force-pushes the latest build of main to the `firmware` branch as two
// files; the board reads them through the GitHub contents API with a
// read-only token.
inline constexpr char kFirmwareVersionUrl[] =
    "https://api.github.com/repos/nicorox247/gale/contents/version.txt?ref=firmware";
inline constexpr char kFirmwareImageUrl[] =
    "https://api.github.com/repos/nicorox247/gale/contents/firmware.bin?ref=firmware";

inline constexpr std::chrono::minutes kUpdateCheckPeriod{1};
static_assert(kUpdateCheckPeriod % kSamplePeriod == std::chrono::seconds{0},
              "checks must stay on a fixed offset from the sampling grid");

// Half a sample period after boot (the first sample is at boot), then every
// kUpdateCheckPeriod: checks always fall midway between two readings, so a
// slow GitHub request never delays a scheduled sample.
inline constexpr std::chrono::milliseconds kFirstUpdateCheck =
    std::chrono::duration_cast<std::chrono::milliseconds>(kSamplePeriod) / 2;

// A newly installed image must reach GitHub within this time, or it is
// rolled back. "Can still fetch updates" is the property that matters: an
// image that cannot would need someone at the board with a USB cable.
inline constexpr std::chrono::minutes kNewImageHealthDeadline{15};
static_assert(kFirstUpdateCheck < kNewImageHealthDeadline);

}  // namespace wx::config
