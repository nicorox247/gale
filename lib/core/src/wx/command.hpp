/// @file
/// @brief Commands typed over USB serial, one per line.
///
/// @verbatim
///   r                  read the sensor now (not logged; see main.cpp)
///   i                  scan the I2C bus
///   show               which settings are stored (secrets are never printed)
///   set KEY VALUE      store a setting in the board's flash; empty value clears it
///   update             check GitHub for new firmware now
///   reboot             restart the board
///   ?                  help
/// @endverbatim
///
/// Parsing is hardware-free and `constexpr`, so it is tested at compile time.
#pragma once

#include <cstdint>
#include <optional>
#include <string_view>

namespace wx {

/// @brief A setting stored on the board (NVS), never in the firmware image
/// or the repo: the firmware is downloadable by anyone with repo access, so
/// it must not carry the house Wi-Fi password or a token.
enum class SettingKey : std::uint8_t {
    WifiSsid,      ///< The Wi-Fi network name. Not secret.
    WifiPassword,  ///< The Wi-Fi password.
    UploadUrl,     ///< Where telemetry is POSTed (e.g. the receiver's `/ingest`).
    GithubToken,   ///< The GitHub PAT used to poll for OTA updates.
};

/// @brief Every `SettingKey`, for iterating (`show`, `set` validation).
inline constexpr SettingKey kAllSettingKeys[] = {SettingKey::WifiSsid, SettingKey::WifiPassword, SettingKey::UploadUrl,
                                                 SettingKey::GithubToken};

/// @brief The name typed after `set`; also the NVS key (NVS keys are at
/// most 15 chars).
[[nodiscard]] constexpr std::string_view to_string(SettingKey k) noexcept {
    switch (k) {
        case SettingKey::WifiSsid: return "ssid";
        case SettingKey::WifiPassword: return "pass";
        case SettingKey::UploadUrl: return "url";
        case SettingKey::GithubToken: return "token";
    }
    return "unknown";
}

/// @brief The inverse of `to_string(SettingKey)`.
/// @return `std::nullopt` if `name` does not match any `SettingKey`.
[[nodiscard]] constexpr std::optional<SettingKey> setting_key_from(std::string_view name) noexcept {
    for (const SettingKey k : kAllSettingKeys)
        if (to_string(k) == name) return k;
    return std::nullopt;
}

/// @brief Whether `k`'s value must never be echoed back by `show`.
///
/// The upload URL counts: for the Google Sheet it is the only thing needed
/// to write rows.
[[nodiscard]] constexpr bool is_secret(SettingKey k) noexcept { return k != SettingKey::WifiSsid; }

/// @brief Which serial command `parse_command()` recognized.
enum class CommandKind : std::uint8_t { Empty, ReadNow, ScanI2c, Show, Set, UpdateNow, Reboot, Help, Invalid };

/// @brief One parsed serial command line.
struct Command {
    CommandKind kind = CommandKind::Empty;  ///< Which command this is.
    std::optional<SettingKey> key{};  ///< Set only.
    std::string_view value{};         ///< Set only: a view into the caller's line.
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

/// @brief Parses one line typed over serial into a `Command`.
/// @param line Must outlive the returned `Command` (its `value` is a view
/// into it). Setting values keep inner spaces (SSIDs can contain them);
/// leading and trailing whitespace is dropped.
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
