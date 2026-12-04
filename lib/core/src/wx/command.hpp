// Commands typed over USB serial, one per line.
//
//   r                  read the sensor now (not logged; see main.cpp)
//   i                  scan the I2C bus
//   show               which settings are stored (secrets are never printed)
//   set <key> <value>  store a setting in the board's flash; empty value clears it
//   update             check GitHub for new firmware now
//   reboot             restart the board
//   ?                  help
//
// Parsing is hardware-free and constexpr, so it is tested at compile time.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace wx {

// Settings stored on the board (NVS), never in the firmware image or the repo:
// the firmware is downloadable by anyone with repo access, so it must not
// carry the house Wi-Fi password or a token.
enum class SettingKey : std::uint8_t { WifiSsid, WifiPassword, UploadUrl, GithubToken };

inline constexpr SettingKey kAllSettingKeys[] = {SettingKey::WifiSsid, SettingKey::WifiPassword, SettingKey::UploadUrl,
                                                 SettingKey::GithubToken};

// The name typed after `set`; also the NVS key (NVS keys are at most 15 chars).
[[nodiscard]] constexpr std::string_view to_string(SettingKey k) noexcept {
    switch (k) {
        case SettingKey::WifiSsid: return "ssid";
        case SettingKey::WifiPassword: return "pass";
        case SettingKey::UploadUrl: return "url";
        case SettingKey::GithubToken: return "token";
    }
    return "unknown";
}

[[nodiscard]] constexpr std::optional<SettingKey> setting_key_from(std::string_view name) noexcept {
    for (const SettingKey k : kAllSettingKeys)
        if (to_string(k) == name) return k;
    return std::nullopt;
}

// Secret settings are never echoed back. The upload URL counts: for the
// Google Sheet it is the only thing needed to write rows.
[[nodiscard]] constexpr bool is_secret(SettingKey k) noexcept { return k != SettingKey::WifiSsid; }

enum class CommandKind : std::uint8_t { Empty, ReadNow, ScanI2c, Show, Set, UpdateNow, Reboot, Help, Invalid };

struct Command {
    CommandKind kind = CommandKind::Empty;
    std::optional<SettingKey> key{};  // Set only
    std::string_view value{};         // Set only: a view into the caller's line
};

namespace detail {
// A command without key or value. (Avoids partial designated initializers,
// which some GCC versions flag under -Wmissing-field-initializers.)
[[nodiscard]] constexpr Command plain(CommandKind kind) noexcept {
    Command c;
    c.kind = kind;
    return c;
}

[[nodiscard]] constexpr bool is_space(char c) noexcept { return c == ' ' || c == '\t' || c == '\r' || c == '\n'; }

[[nodiscard]] constexpr std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && is_space(s.front())) s.remove_prefix(1);
    while (!s.empty() && is_space(s.back())) s.remove_suffix(1);
    return s;
}
}  // namespace detail

// `line` must outlive the returned Command (value is a view into it).
// Setting values keep inner spaces (SSIDs can contain them); leading and
// trailing whitespace is dropped.
[[nodiscard]] constexpr Command parse_command(std::string_view line) noexcept {
    line = detail::trim(line);
    if (line.empty()) return {};

    const auto space = line.find(' ');
    const std::string_view word = line.substr(0, space);
    const std::string_view rest = space == std::string_view::npos ? std::string_view{} : detail::trim(line.substr(space));

    if (word == "set") {
        const auto key_end = rest.find(' ');
        const auto key = setting_key_from(rest.substr(0, key_end));
        if (!key) return detail::plain(CommandKind::Invalid);
        const std::string_view value =
            key_end == std::string_view::npos ? std::string_view{} : detail::trim(rest.substr(key_end));
        return {.kind = CommandKind::Set, .key = key, .value = value};
    }

    // Every other command takes no argument.
    if (!rest.empty()) return detail::plain(CommandKind::Invalid);
    if (word == "r") return detail::plain(CommandKind::ReadNow);
    if (word == "i") return detail::plain(CommandKind::ScanI2c);
    if (word == "show") return detail::plain(CommandKind::Show);
    if (word == "update") return detail::plain(CommandKind::UpdateNow);
    if (word == "reboot") return detail::plain(CommandKind::Reboot);
    if (word == "?" || word == "help") return detail::plain(CommandKind::Help);
    return detail::plain(CommandKind::Invalid);
}

}  // namespace wx
