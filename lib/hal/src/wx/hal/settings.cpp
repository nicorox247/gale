#include "settings.hpp"

#include <Preferences.h>

namespace wx::hal {

namespace {

constexpr char kNamespace[] = "wx";
constexpr char kRejectedVersionKey[] = "rejected_fw";

// Preferences closes its NVS handle in its destructor, so each function's
// handle is released on every path out of it.
template <std::size_t N>
void read_into(Preferences& prefs, const char* key, FixedText<N>& out) noexcept {
    out.clear();
    if (!prefs.isKey(key)) return;
    (void)prefs.getString(key, out.buffer(), FixedText<N>::buffer_size());
    out.sync_size();
}

// Text is the FixedText type of the field being saved, so the length limit
// checked here is the one load_settings() reads back.
template <class Text>
[[nodiscard]] SaveResult write_checked(const char* key, std::string_view value) noexcept {
    Text text;
    if (!text.assign(value)) return SaveResult::TooLong;
    Preferences prefs;
    if (!prefs.begin(kNamespace, false)) return SaveResult::StorageError;
    if (text.empty()) return prefs.isKey(key) && !prefs.remove(key) ? SaveResult::StorageError : SaveResult::Cleared;
    return prefs.putString(key, text.c_str()) == text.size() ? SaveResult::Saved : SaveResult::StorageError;
}

}  // namespace

std::string_view DeviceSettings::value(SettingKey key) const noexcept {
    switch (key) {
        case SettingKey::WifiSsid: return wifi_ssid.view();
        case SettingKey::WifiPassword: return wifi_password.view();
        case SettingKey::UploadUrl: return upload_url.view();
        case SettingKey::GithubToken: return github_token.view();
    }
    return {};
}

DeviceSettings load_settings() noexcept {
    DeviceSettings s;
    Preferences prefs;
    if (!prefs.begin(kNamespace, true)) return s;  // nothing stored yet
    read_into(prefs, to_string(SettingKey::WifiSsid).data(), s.wifi_ssid);
    read_into(prefs, to_string(SettingKey::WifiPassword).data(), s.wifi_password);
    read_into(prefs, to_string(SettingKey::UploadUrl).data(), s.upload_url);
    read_into(prefs, to_string(SettingKey::GithubToken).data(), s.github_token);
    return s;
}

SaveResult save_setting(SettingKey key, std::string_view value) noexcept {
    // to_string() returns views of string literals, so .data() is zero-terminated.
    const char* name = to_string(key).data();
    switch (key) {
        case SettingKey::WifiSsid: return write_checked<decltype(DeviceSettings::wifi_ssid)>(name, value);
        case SettingKey::WifiPassword: return write_checked<decltype(DeviceSettings::wifi_password)>(name, value);
        case SettingKey::UploadUrl: return write_checked<decltype(DeviceSettings::upload_url)>(name, value);
        case SettingKey::GithubToken: return write_checked<decltype(DeviceSettings::github_token)>(name, value);
    }
    return SaveResult::StorageError;
}

FixedText<40> load_rejected_version() noexcept {
    FixedText<40> v;
    Preferences prefs;
    if (prefs.begin(kNamespace, true)) read_into(prefs, kRejectedVersionKey, v);
    return v;
}

void save_rejected_version(std::string_view version) noexcept {
    (void)write_checked<FixedText<40>>(kRejectedVersionKey, version);
}

}  // namespace wx::hal
