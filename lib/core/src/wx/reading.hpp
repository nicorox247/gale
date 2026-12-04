// One sensor reading, the ways a read can fail, and a telemetry packet.
#pragma once

#include <cstdint>
#include <expected>
#include <string_view>

#include "units.hpp"

namespace wx {

struct Reading {
    Temperature temperature{};
    RelHumidity humidity{};
    Pressure pressure{};
    GasResistance gas{};
};

// A failed read is routine on a breadboard and is handled right where it
// happens, so it is a value (std::expected), not an exception.
enum class SensorError : std::uint8_t { NotFound, ReadFailed, OutOfRange };

[[nodiscard]] constexpr std::string_view to_string(SensorError e) noexcept {
    switch (e) {
        case SensorError::NotFound: return "not_found";
        case SensorError::ReadFailed: return "read_failed";
        case SensorError::OutOfRange: return "out_of_range";
    }
    return "unknown";
}

// Physically possible near the ground. Values outside these bounds mean a
// wiring or bus fault, not weather.
[[nodiscard]] constexpr bool plausible(const Reading& r) noexcept {
    return r.pressure.value >= 300.0f && r.pressure.value <= 1100.0f &&
           r.temperature.value >= -90.0f && r.temperature.value <= 85.0f &&
           r.humidity.value >= 0.0f && r.humidity.value <= 100.0f &&
           r.gas.value >= 0.0f;
}

struct Packet {
    std::string_view firmware{};    // build id (git commit), so every row says which code produced it
    std::uint32_t seq = 0;          // increments every tick; gaps in seq = lost packets
    std::int64_t unix_s = 0;        // NTP time; 0 until the clock has synced
    std::int64_t uptime_ms = 0;     // steady time since boot
    std::expected<Reading, SensorError> result = std::unexpected(SensorError::NotFound);
};

}  // namespace wx
