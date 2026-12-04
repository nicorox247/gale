// Wi-Fi with bounded waiting: nothing here can block the sampling loop
// indefinitely. After the first connection the ESP32's own auto-reconnect
// takes over.
#pragma once

#include <chrono>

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

private:
    const char* ssid_;
    const char* password_;
};

}  // namespace wx::hal
