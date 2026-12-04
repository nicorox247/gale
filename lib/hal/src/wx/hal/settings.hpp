// Settings stored in the board's flash (NVS), entered over USB serial.
//
// They survive reboots and over-the-air updates, and never appear in the
// firmware image, the repo or CI. Loaded once in setup() into fixed buffers.
#pragma once

#include <string_view>

#include <wx/command.hpp>
#include <wx/fixed_text.hpp>

namespace wx::hal {

struct DeviceSettings {
    FixedText<32> wifi_ssid;      // 802.11: at most 32 bytes
    FixedText<63> wifi_password;  // WPA2-Personal: at most 63 characters
    FixedText<255> upload_url;    // Google Sheet web-app URL, or http://<mac>:8000/ingest
    FixedText<255> github_token;  // fine-grained, read-only, this repo only

    [[nodiscard]] std::string_view value(SettingKey key) const noexcept;
    [[nodiscard]] bool is_set(SettingKey key) const noexcept { return !value(key).empty(); }
};

[[nodiscard]] DeviceSettings load_settings() noexcept;

enum class SaveResult : unsigned char { Saved, Cleared, TooLong, StorageError };

// Stores `value` under `key`; an empty value removes the key. Takes effect
// after a reboot (settings are read once, in setup).
[[nodiscard]] SaveResult save_setting(SettingKey key, std::string_view value) noexcept;

// The version that failed its health check and was rolled back, so the old
// image does not download it again. Empty if none.
[[nodiscard]] FixedText<40> load_rejected_version() noexcept;
void save_rejected_version(std::string_view version) noexcept;

}  // namespace wx::hal
