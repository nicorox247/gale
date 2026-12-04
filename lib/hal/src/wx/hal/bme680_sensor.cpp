#include "bme680_sensor.hpp"

#include <array>

namespace wx::hal {

std::expected<std::uint8_t, SensorError> Bme680Sensor::begin() noexcept {
    constexpr std::array<std::uint8_t, 2> kAddresses{0x77, 0x76};
    for (const std::uint8_t addr : kAddresses) {
        if (bme_.begin(addr)) {
            // Fixed settings so every reading is taken the same way; the gas
            // heater warms the die slightly, and a fixed cadence keeps that
            // offset constant.
            bme_.setTemperatureOversampling(BME680_OS_8X);
            bme_.setHumidityOversampling(BME680_OS_2X);
            bme_.setPressureOversampling(BME680_OS_4X);
            bme_.setIIRFilterSize(BME680_FILTER_SIZE_3);
            bme_.setGasHeater(320, 150);  // 320 degC for 150 ms
            ready_ = true;
            return addr;
        }
    }
    ready_ = false;
    return std::unexpected(SensorError::NotFound);
}

std::expected<Reading, SensorError> Bme680Sensor::read() noexcept {
    if (!ready_) return std::unexpected(SensorError::NotFound);
    if (!bme_.performReading()) {
        ready_ = false;  // force a re-probe next tick: on a breadboard this is usually a loose wire
        return std::unexpected(SensorError::ReadFailed);
    }
    const Reading r{
        .temperature = Temperature{bme_.temperature},
        .humidity = RelHumidity{bme_.humidity},
        .pressure = Pressure{static_cast<float>(bme_.pressure) / 100.0f},  // Pa -> hPa
        .gas = GasResistance{static_cast<float>(bme_.gas_resistance) / 1000.0f},  // ohm -> kohm
    };
    if (!plausible(r)) return std::unexpected(SensorError::OutOfRange);
    return r;
}

}  // namespace wx::hal
