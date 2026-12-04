// Wi-Fi with bounded waiting: nothing here can block the sampling loop
// indefinitely. After the first connection the ESP32's own auto-reconnect
// takes over.
#pragma once

#include <chrono>
#include <string_view>

#include <WiFi.h>

namespace wx::hal {

class WifiLink {
public:
    WifiLink(const char* ssid, const char* password) noexcept : ssid_{ssid}, password_{password} {}

    void start() noexcept {
        WiFi.mode(WIFI_STA);
        WiFi.setAutoReconnect(true);
        WiFi.begin(ssid_, password_);
    }

    [[nodiscard]] bool wait_connected(std::chrono::milliseconds timeout) const noexcept {
        const auto deadline = millis() + static_cast<unsigned long>(timeout.count());
        while (!connected() && static_cast<long>(deadline - millis()) > 0) delay(100);
        return connected();
    }

    [[nodiscard]] bool connected() const noexcept { return WiFi.status() == WL_CONNECTED; }

    // The driver's view of the link, in words, for the `show` command.
    [[nodiscard]] static std::string_view status_text() noexcept {
        switch (WiFi.status()) {
            case WL_CONNECTED: return "connected";
            case WL_NO_SSID_AVAIL: return "network not found (name, or not 2.4 GHz?)";
            case WL_CONNECT_FAILED: return "connection failed (wrong password?)";
            case WL_CONNECTION_LOST: return "connection lost; reconnecting";
            case WL_DISCONNECTED: return "disconnected; retrying";
            case WL_IDLE_STATUS: return "joining";
            case WL_STOPPED: return "stopped";
            default: return "unknown";
        }
    }

private:
    const char* ssid_;
    const char* password_;
};

}  // namespace wx::hal
