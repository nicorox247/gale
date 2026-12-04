// Build-time configuration. Secrets live in include/secrets.h (git-ignored);
// without it the board still runs and streams readings over USB only.
#pragma once

#include <chrono>
#include <cstddef>
#include <string_view>

#if __has_include("secrets.h")
#include "secrets.h"
#else
#warning "include/secrets.h not found: Wi-Fi disabled, readings go to USB serial only. Copy include/secrets.example.h to include/secrets.h to enable Wi-Fi."
namespace wx::secrets {
inline constexpr char kWifiSsid[] = "";
inline constexpr char kWifiPassword[] = "";
inline constexpr char kReceiverUrl[] = "";
}  // namespace wx::secrets
#endif

#ifndef WX_SAMPLE_SECONDS
#define WX_SAMPLE_SECONDS 60
#endif

namespace wx::config {

inline constexpr std::string_view kDeviceId = "wx-node-01";

// I2C on the ESP32-S3 dev board. GPIO 35-37 are taken by the octal PSRAM.
inline constexpr int kSdaPin = 8;
inline constexpr int kSclPin = 9;

inline constexpr std::chrono::seconds kSamplePeriod{WX_SAMPLE_SECONDS};
static_assert(kSamplePeriod >= std::chrono::seconds{1}, "sample period must be at least 1 s");

// 3 hours of history plus the current sample, at the 60 s cadence.
inline constexpr std::size_t kHistorySlots = 181;

inline constexpr std::chrono::milliseconds kWifiConnectTimeout{15'000};
inline constexpr std::chrono::milliseconds kHttpTimeout{2'000};
inline constexpr std::chrono::milliseconds kNtpTimeout{10'000};

[[nodiscard]] consteval bool wifi_enabled() { return std::string_view{secrets::kWifiSsid}.size() > 0; }
[[nodiscard]] consteval bool receiver_enabled() { return std::string_view{secrets::kReceiverUrl}.size() > 0; }

}  // namespace wx::config
