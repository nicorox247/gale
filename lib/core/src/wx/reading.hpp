/// @file
/// @brief One sensor reading (`Reading`) and the ways a read can fail
/// (`SensorError`).
#pragma once

#include <cstdint>
#include <string_view>

#include "units.hpp"

namespace wx {

/// @brief One BME680 sample: temperature, humidity, pressure, and gas
/// resistance, each a strongly typed `wx::Point`.
struct Reading {
    Temperature temperature{};  ///< Air temperature.
    RelHumidity humidity{};     ///< Relative humidity.
    Pressure pressure{};        ///< Station pressure (not sea-level-corrected; see `to_sea_level()`).
    GasResistance gas{};        ///< BME680 gas sensor resistance.
};

/// @brief Why a sensor read failed.
///
/// A failed read is routine on a breadboard and is handled right where it
/// happens, so it is a value (`std::expected`), not an exception.
enum class SensorError : std::uint8_t {
    NotFound,    ///< The sensor did not answer on the I2C bus.
    ReadFailed,  ///< The sensor answered but the read/measurement itself failed.
    OutOfRange,  ///< The sensor returned a reading outside `plausible()`'s bounds.
};

/// @brief The lowercase, snake_case name of `e`, for logs and telemetry JSON.
[[nodiscard]] constexpr std::string_view to_string(SensorError e) noexcept {
    switch (e) {
        case SensorError::NotFound: return "not_found";
        case SensorError::ReadFailed: return "read_failed";
        case SensorError::OutOfRange: return "out_of_range";
    }
    return "unknown";
}

/// @brief Whether `r` is physically possible near the ground.
///
/// Values outside these bounds mean a wiring or bus fault, not weather.
[[nodiscard]] constexpr bool plausible(const Reading& r) noexcept {
    return r.pressure.value >= 300.0f && r.pressure.value <= 1100.0f &&
           r.temperature.value >= -90.0f && r.temperature.value <= 85.0f &&
           r.humidity.value >= 0.0f && r.humidity.value <= 100.0f &&
           r.gas.value >= 0.0f;
}

}  // namespace wx
