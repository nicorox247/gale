#include "ota.hpp"

#include <array>
#include <cstdio>

#include <esp_crt_bundle.h>
#include <esp_https_ota.h>
#include <esp_ota_ops.h>
#include <esp_system.h>

#include "http_session.hpp"
#include "settings.hpp"
#include "watchdog.hpp"

// Arduino's startup code confirms every newly installed image as soon as it
// boots unless this returns true. Returning true leaves that decision to us:
// the image is confirmed only once it has proven it can reach GitHub.
extern "C" bool verifyRollbackLater() { return true; }

namespace wx::hal {

namespace {

constexpr char kAccept[] = "application/vnd.github.raw+json";  // file bytes, not JSON metadata
constexpr char kApiVersion[] = "2022-11-28";

// "token <token>", built once per update attempt. esp_https_ota's header
// callback takes no context argument, so the image download reads it here.
// GitHub's REST API docs call this the scheme for personal access tokens
// ("Bearer" is documented for GitHub App/OAuth tokens); use it here too,
// even though in practice a fresh fine-grained PAT also worked with
// "Bearer" once it had a minute to propagate on GitHub's side.
std::array<char, 8 + 256> g_authorization{};

[[nodiscard]] bool set_authorization(std::string_view token) noexcept {
    const int n = std::snprintf(g_authorization.data(), g_authorization.size(), "token %.*s",
                                static_cast<int>(token.size()), token.data());
    return n > 0 && static_cast<std::size_t>(n) < g_authorization.size();
}

// Verified live on wx-node-01 2026-12-10: push -> CI build/publish -> this
// device's own update check picks it up and installs it unattended.

esp_err_t add_github_headers(esp_http_client_handle_t client) {
    (void)esp_http_client_set_header(client, "Authorization", g_authorization.data());
    (void)esp_http_client_set_header(client, "Accept", kAccept);
    (void)esp_http_client_set_header(client, "X-GitHub-Api-Version", kApiVersion);
    return ESP_OK;
}

// One firmware download in progress, bound to a scope. Unless run() reaches
// esp_https_ota_finish, the destructor aborts it, discarding the partial
// image; the running image is never touched either way.
class OtaDownload {
public:
    explicit OtaDownload(const esp_https_ota_config_t& config) noexcept
        : begin_error_{esp_https_ota_begin(&config, &handle_)} {}

    OtaDownload(const OtaDownload&) = delete;
    OtaDownload& operator=(const OtaDownload&) = delete;

    ~OtaDownload() {
        if (handle_ != nullptr) (void)esp_https_ota_abort(handle_);
    }

    // Downloads and writes the whole image, feeding the watchdog between
    // chunks. On ESP_OK the new image is set to boot next.
    [[nodiscard]] esp_err_t run() noexcept {
        if (begin_error_ != ESP_OK) return begin_error_;
        esp_err_t err = ESP_OK;
        do {
            err = esp_https_ota_perform(handle_);
            feed_watchdog();
        } while (err == ESP_ERR_HTTPS_OTA_IN_PROGRESS);
        if (err != ESP_OK) return err;
        if (!esp_https_ota_is_complete_data_received(handle_)) return ESP_ERR_INVALID_SIZE;
        const esp_err_t finished = esp_https_ota_finish(handle_);  // releases the handle, success or not
        handle_ = nullptr;
        return finished;
    }

private:
    esp_https_ota_handle_t handle_ = nullptr;
    esp_err_t begin_error_ = ESP_FAIL;
};

[[nodiscard]] std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.back() == '\n' || s.back() == '\r' || s.back() == ' ')) s.remove_suffix(1);
    while (!s.empty() && (s.front() == '\n' || s.front() == '\r' || s.front() == ' ')) s.remove_prefix(1);
    return s;
}

}  // namespace

UpdateOutcome update_from_github(const FirmwareSource& source, std::string_view current_version, std::string_view token,
                                 std::chrono::milliseconds timeout, bool install_rejected) noexcept {
    UpdateOutcome out;
    if (!set_authorization(token)) return out;

    // 1. Which version does GitHub have?
    {
        HttpSession session{source.version_url, timeout};
        session.set_header("Authorization", g_authorization.data());
        session.set_header("Accept", kAccept);
        session.set_header("X-GitHub-Api-Version", kApiVersion);
        std::array<char, 64> body{};
        const int n = session.get_small(body);
        if (n <= 0 || !out.remote_version.assign(trim({body.data(), static_cast<std::size_t>(n)})) ||
            out.remote_version.empty()) {
            out.detail = n;
            return out;  // CheckFailed
        }
    }  // ~HttpSession closes the connection before the download opens another

    if (out.remote_version.view() == current_version) {
        out.result = UpdateResult::UpToDate;
        return out;
    }
    if (!install_rejected && out.remote_version.view() == load_rejected_version().view()) {
        out.result = UpdateResult::SkippedRejected;
        return out;
    }

    // 2. Download into the other app slot. The running image is not touched,
    //    so any failure here leaves the board exactly as it was.
    const esp_http_client_config_t http{
        .url = source.image_url,
        .user_agent = "wx-nowcaster",
        .timeout_ms = static_cast<int>(timeout.count()),
        .buffer_size = 2048,
        .buffer_size_tx = 1024,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .keep_alive_enable = true,
    };
    const esp_https_ota_config_t ota{
        .http_config = &http,
        .http_client_init_cb = add_github_headers,
    };
    if (const esp_err_t err = OtaDownload{ota}.run(); err != ESP_OK) {
        out.result = UpdateResult::InstallFailed;
        out.detail = err;
        return out;
    }
    esp_restart();  // boots the new image, pending verification
}

bool awaiting_confirmation() noexcept {
    esp_ota_img_states_t state{};
    return esp_ota_get_state_partition(esp_ota_get_running_partition(), &state) == ESP_OK &&
           state == ESP_OTA_IMG_PENDING_VERIFY;
}

void confirm_image() noexcept { (void)esp_ota_mark_app_valid_cancel_rollback(); }

void reject_image(std::string_view version) noexcept {
    save_rejected_version(version);
    (void)esp_ota_mark_app_invalid_rollback_and_reboot();  // does not return if a previous image exists
    // No previous image to return to (e.g. the first OTA after a USB flash
    // erased it): keep this one rather than reboot into it forever.
    confirm_image();
}

}  // namespace wx::hal
