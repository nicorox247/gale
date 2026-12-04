// The BME680 behind a small interface: begin() finds it, read() returns a
// Reading or a SensorError.
#pragma once

#include <cstdint>
#include <expected>

#include <Adafruit_BME680.h>
#include <Wire.h>

#include <wx/reading.hpp>

namespace wx::hal {

class Bme680Sensor {
public:
    explicit Bme680Sensor(TwoWire& wire) noexcept : bme_{&wire} {}

    Bme680Sensor(const Bme680Sensor&) = delete;
    Bme680Sensor& operator=(const Bme680Sensor&) = delete;

    // Tries both I2C addresses; returns the one that answered.
    [[nodiscard]] std::expected<std::uint8_t, SensorError> begin() noexcept;

    [[nodiscard]] std::expected<Reading, SensorError> read() noexcept;

    [[nodiscard]] bool ready() const noexcept { return ready_; }

private:
    Adafruit_BME680 bme_;
    bool ready_ = false;
};

}  // namespace wx::hal
