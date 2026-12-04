// One HTTP request's lifetime, bound to a scope.
//
// The constructor opens the session; the destructor closes it on every exit
// path, including early returns. Copy and move are deleted, so a session
// cannot outlive the scope that created it.
#pragma once

#include <chrono>
#include <cstdint>
#include <string_view>

#include <HTTPClient.h>

namespace wx::hal {

class HttpSession {
public:
    HttpSession(HTTPClient& client, const char* url, std::chrono::milliseconds timeout) noexcept
        : client_{client}, open_{client_.begin(url)} {
        if (open_) {
            client_.setConnectTimeout(static_cast<std::int32_t>(timeout.count()));
            client_.setTimeout(static_cast<std::uint16_t>(timeout.count()));
            client_.addHeader("Content-Type", "application/json");
        }
    }

    HttpSession(const HttpSession&) = delete;
    HttpSession& operator=(const HttpSession&) = delete;

    ~HttpSession() {
        if (open_) client_.end();
    }

    [[nodiscard]] bool is_open() const noexcept { return open_; }

    // Returns the HTTP status, or a negative HTTPClient error code.
    [[nodiscard]] int post(std::string_view body) noexcept {
        if (!open_) return -1;
        // HTTPClient::POST takes a non-const pointer but does not modify the
        // payload. The cast is confined here so callers keep a const interface.
        auto* bytes = reinterpret_cast<std::uint8_t*>(const_cast<char*>(body.data()));
        return client_.POST(bytes, body.size());
    }

private:
    HTTPClient& client_;
    bool open_ = false;
};

}  // namespace wx::hal
