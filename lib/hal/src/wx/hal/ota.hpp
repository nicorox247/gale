// Over-the-air updates pulled from GitHub, with automatic rollback.
//
// The board polls; nothing can push to it (it sits behind a home router).
//
//   1. GET version.txt. If it differs from the running version, download
//      firmware.bin into the other app slot (the running image is untouched)
//      and reboot into it.
//   2. The new image boots "pending verification". It must reach GitHub again
//      within a deadline (see config.hpp); then it is confirmed and kept.
//   3. If it crashes, hangs and is reset, or misses the deadline, the
//      bootloader goes back to the previous image, and that version is
//      remembered so the old image does not install it again.
#pragma once

#include <chrono>
#include <string_view>

#include <wx/fixed_text.hpp>

namespace wx::hal {

struct FirmwareSource {
    const char* version_url;  // a short text file with the version id
    const char* image_url;    // the application image (firmware.bin)
};

enum class UpdateResult : unsigned char {
    UpToDate,         // reached GitHub; already running that version
    SkippedRejected,  // reached GitHub; its version was rolled back before
    CheckFailed,      // could not read the version from GitHub
    InstallFailed,    // download or flash write failed; still on this image
};

[[nodiscard]] constexpr std::string_view to_string(UpdateResult r) noexcept {
    switch (r) {
        case UpdateResult::UpToDate: return "up to date";
        case UpdateResult::SkippedRejected: return "skipped (that version was rolled back)";
        case UpdateResult::CheckFailed: return "check failed";
        case UpdateResult::InstallFailed: return "install failed";
    }
    return "unknown";
}

// GitHub answered the version request: the network path updates depend on works.
[[nodiscard]] constexpr bool reached_github(UpdateResult r) noexcept {
    return r != UpdateResult::CheckFailed;
}

struct UpdateOutcome {
    UpdateResult result = UpdateResult::CheckFailed;
    FixedText<40> remote_version;  // empty if the check failed
    int detail = 0;                // HTTP status or esp_err_t, for diagnostics
};

// Returns only if no update was installed. On success it reboots into the
// new image and does not return. `install_rejected` re-tries a version that
// was rolled back (the `update` serial command).
[[nodiscard]] UpdateOutcome update_from_github(const FirmwareSource& source, std::string_view current_version,
                                               std::string_view token, std::chrono::milliseconds timeout,
                                               bool install_rejected) noexcept;

// True on the first boot(s) of an image installed over the air that has not
// been confirmed yet.
[[nodiscard]] bool awaiting_confirmation() noexcept;

// Keep this image: the bootloader will no longer roll it back.
void confirm_image() noexcept;

// Remember `version` as bad and reboot into the previous image. Returns only
// if there is no previous image; then this one is kept (confirmed).
void reject_image(std::string_view version) noexcept;

}  // namespace wx::hal
