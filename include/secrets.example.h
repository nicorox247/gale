// Copy this file to include/secrets.h and fill in your values.
// include/secrets.h is git-ignored; never commit it.
#pragma once

namespace wx::secrets {

// The ESP32-S3 only joins 2.4 GHz networks. Campus WPA2-Enterprise networks
// (eduroam) need a different login and are not supported here; use home
// Wi-Fi or a phone hotspot.
inline constexpr char kWifiSsid[] = "your-2.4GHz-network";
inline constexpr char kWifiPassword[] = "your-password";

// Your Mac's address on the same network (macOS: `ipconfig getifaddr en0`).
inline constexpr char kReceiverUrl[] = "http://192.168.1.23:8000/ingest";

}  // namespace wx::secrets
