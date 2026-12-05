#include "history_store.hpp"

#include <Preferences.h>

namespace wx::hal {

namespace {

constexpr char kNamespace[] = "wx-hist";
constexpr char kBlobKey[] = "ring";
constexpr char kSavedAtKey[] = "saved_at";

}  // namespace

bool save_history(const void* data, std::size_t size, std::int64_t unix_s) noexcept {
    Preferences prefs;
    if (!prefs.begin(kNamespace, false)) return false;
    const bool ok = prefs.putBytes(kBlobKey, data, size) == size &&
                     prefs.putLong64(kSavedAtKey, unix_s) == sizeof(std::int64_t);
    prefs.end();
    return ok;
}

bool load_history(void* data, std::size_t size, std::int64_t now_unix_s, std::int64_t max_age_s) noexcept {
    Preferences prefs;
    if (!prefs.begin(kNamespace, true)) return false;

    const bool size_matches = prefs.isKey(kBlobKey) && prefs.getBytesLength(kBlobKey) == size;
    const std::int64_t saved_at = prefs.getLong64(kSavedAtKey, 0);
    const bool fresh_enough = saved_at > 0 && now_unix_s >= saved_at && (now_unix_s - saved_at) <= max_age_s;

    bool ok = false;
    if (size_matches && fresh_enough) ok = prefs.getBytes(kBlobKey, data, size) == size;
    prefs.end();
    return ok;
}

}  // namespace wx::hal
