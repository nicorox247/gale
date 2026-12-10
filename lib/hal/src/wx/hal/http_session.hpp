// One HTTP(S) request's lifetime, bound to a scope.
//
// Owns an ESP-IDF HTTP client through a unique_ptr whose deleter calls
// esp_http_client_cleanup, so the connection is closed and its buffers freed
// on every exit path. Copy and move are deleted: a session cannot outlive the
// scope that created it. HTTPS servers are verified against the certificate
// bundle built into ESP-IDF.
#pragma once

#include <array>
#include <chrono>
#include <cstddef>
#include <memory>
#include <span>
#include <string_view>
#include <type_traits>

#include <esp_crt_bundle.h>
#include <esp_http_client.h>

namespace wx::hal {

class HttpSession {
public:
    // `url` must stay valid for the session's lifetime.
    HttpSession(const char* url, std::chrono::milliseconds timeout) noexcept : client_{make_client(url, timeout)} {}

    HttpSession(const HttpSession&) = delete;
    HttpSession& operator=(const HttpSession&) = delete;

    [[nodiscard]] bool is_open() const noexcept { return client_ != nullptr; }

    // Both arguments must be zero-terminated and outlive the request.
    void set_header(const char* name, const char* value) noexcept {
        if (client_) (void)esp_http_client_set_header(client_.get(), name, value);
    }

    // POSTs `body` as JSON. Returns the HTTP status, or -1 if the request
    // could not be sent. Redirects are not followed: Google Apps Script
    // stores the row and then answers 302, which counts as delivered.
    [[nodiscard]] int post_json(std::string_view body) noexcept {
        if (!client_) return -1;
        esp_http_client_handle_t c = client_.get();
        (void)esp_http_client_set_method(c, HTTP_METHOD_POST);
        (void)esp_http_client_set_header(c, "Content-Type", "application/json");
        (void)esp_http_client_set_post_field(c, body.data(), static_cast<int>(body.size()));
        if (esp_http_client_perform(c) != ESP_OK) return -1;
        return esp_http_client_get_status_code(c);
    }

    // GETs a small body into `out`. Returns the bytes read, or -1
    // on a transport error or a status other than 200. Never writes past `out`.
    [[nodiscard]] int get_small(std::span<char> out) noexcept {
        if (!client_) return -1;
        esp_http_client_handle_t c = client_.get();
        if (esp_http_client_open(c, 0) != ESP_OK) return -1;
        (void)esp_http_client_fetch_headers(c);
        if (esp_http_client_get_status_code(c) != 200) return -1;
        int total = 0;
        while (static_cast<std::size_t>(total) < out.size()) {
            const int n = esp_http_client_read(c, out.data() + total, static_cast<int>(out.size()) - total);
            if (n <= 0) break;
            total += n;
        }
        return total;
    }

    // GETs a line-oriented text body, invoking `on_line(std::string_view)` once
    // per line (without trailing '\n'). Uses small fixed buffers so multi-KB
    // responses never risk overflowing the ESP32 task stack. Returns the HTTP
    // status code, or -1 on a transport error.
    template <class Callback>
    [[nodiscard]] int get_lines(Callback&& on_line) noexcept {
        if (!client_) return -1;
        esp_http_client_handle_t c = client_.get();
        if (esp_http_client_open(c, 0) != ESP_OK) return -1;
        if (esp_http_client_fetch_headers(c) < 0) return -1;
        const int status = esp_http_client_get_status_code(c);
        if (status != 200) return status;

        std::array<char, 512> chunk{};
        std::array<char, 128> line{};
        std::size_t line_len = 0;
        bool overflow = false;

        while (true) {
            const int n = esp_http_client_read(c, chunk.data(), static_cast<int>(chunk.size()));
            if (n < 0) return -1;
            if (n == 0) break;
            for (int i = 0; i < n; ++i) {
                const char ch = chunk[static_cast<std::size_t>(i)];
                if (ch == '\n') {
                    on_line(overflow ? std::string_view{} : std::string_view{line.data(), line_len});
                    line_len = 0;
                    overflow = false;
                } else if (line_len < line.size()) {
                    line[line_len++] = ch;
                } else {
                    overflow = true;
                }
            }
        }
        if (line_len > 0 || overflow) {
            on_line(overflow ? std::string_view{} : std::string_view{line.data(), line_len});
        }
        return status;
    }

    [[nodiscard]] static bool delivered(int status) noexcept {
        return (status >= 200 && status < 300) || status == 302 || status == 303;
    }

private:
    struct Cleanup {
        void operator()(esp_http_client_handle_t c) const noexcept { (void)esp_http_client_cleanup(c); }
    };
    using ClientPtr = std::unique_ptr<std::remove_pointer_t<esp_http_client_handle_t>, Cleanup>;

    static ClientPtr make_client(const char* url, std::chrono::milliseconds timeout) noexcept {
        const esp_http_client_config_t config{
            .url = url,
            .user_agent = "wx-nowcaster",
            .timeout_ms = static_cast<int>(timeout.count()),
            .disable_auto_redirect = true,
            .crt_bundle_attach = esp_crt_bundle_attach,
        };
        return ClientPtr{esp_http_client_init(&config)};
    }

    ClientPtr client_;
};

}  // namespace wx::hal
