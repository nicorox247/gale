/// @file
/// @brief A telemetry packet (`Packet`), and `to_json()`: `Packet` -> one
/// line of JSON written into a caller-owned buffer (no heap).
///
/// Exhibit 5 baseline: this uses `snprintf`, with every argument cast to the
/// exact type its specifier expects. The planned upgrade is
/// `std::format_to_n`, which checks the format string against the arguments
/// at compile time.
#pragma once

#include <array>
#include <cstdio>
#include <cstdint>
#include <expected>
#include <optional>
#include <span>
#include <string_view>

#include "forecaster.hpp"
#include "reading.hpp"
#include "zambretti.hpp"

namespace wx {

/// @brief One tick's worth of state to upload: the reading (or why it
/// failed), both forecasts, and bookkeeping (firmware id, sequence, time).
struct Packet {
    std::string_view firmware{};    ///< Build id (git commit), so every row says which code produced it.
    std::uint32_t seq = 0;          ///< Increments every tick; gaps in seq = lost packets.
    std::int64_t unix_s = 0;        ///< NTP time; 0 until the clock has synced.
    std::int64_t uptime_ms = 0;     ///< Steady time since boot.
    std::expected<Reading, SensorError> result = std::unexpected(SensorError::NotFound);  ///< The reading, or why it failed.
    std::optional<ZambrettiForecast> zambretti{};  ///< Empty until 3 h of history and a synced clock.
    std::optional<Forecast> forecast{};            ///< Empty until 6 h of history and a synced clock.
};

/// @brief Formats `p` as one line of JSON into `out` (no heap allocation).
/// @param p The packet to format.
/// @param device The device id to embed (e.g. "wx-node-01").
/// @param out Caller-owned scratch buffer; the returned view points into it.
/// @return The JSON text (a view into `out`), or `std::nullopt` if it did
/// not fit. Schema source of truth: `docs/telemetry-schema.json`.
[[nodiscard]] inline std::optional<std::string_view> to_json(const Packet& p, std::string_view device,
                                                             std::span<char> out) noexcept {
    // "zambretti": either "E: Fine, possible showers" (quoted) or null.
    std::array<char, 96> zamb_json{};
    if (p.zambretti) {
        const auto& z = *p.zambretti;
        const int m = std::snprintf(zamb_json.data(), zamb_json.size(), R"("%c: %s%.*s")", z.letter,
                                    z.exceptional ? "Exceptional weather, " : "", static_cast<int>(z.text.size()),
                                    z.text.data());
        if (m < 0 || static_cast<std::size_t>(m) >= zamb_json.size()) return std::nullopt;
    } else {
        (void)std::snprintf(zamb_json.data(), zamb_json.size(), "null");
    }

    // "forecast": either {"rain_prob":0.142,"temp_6h_c":12.34,"p_6h_hpa":1014.20} or null.
    std::array<char, 96> mlp_json{};
    if (p.forecast) {
        const auto& f = *p.forecast;
        const int m = std::snprintf(mlp_json.data(), mlp_json.size(),
                                    R"({"rain_prob":%.3f,"temp_6h_c":%.2f,"p_6h_hpa":%.2f})",
                                    static_cast<double>(f.rain_prob), static_cast<double>(f.temp_6h.value),
                                    static_cast<double>(f.pressure_6h.value));
        if (m < 0 || static_cast<std::size_t>(m) >= mlp_json.size()) return std::nullopt;
    } else {
        (void)std::snprintf(mlp_json.data(), mlp_json.size(), "null");
    }

    int n = 0;
    if (p.result) {
        const Reading& r = *p.result;
        n = std::snprintf(out.data(), out.size(),
                          R"({"device":"%.*s","fw":"%.*s","seq":%lu,"t":%lld,"uptime_ms":%lld,"ok":true,)"
                          R"("temp_c":%.2f,"rh_pct":%.2f,"p_hpa":%.4f,"gas_kohm":%.2f,"zambretti":%s,"forecast":%s})",
                          static_cast<int>(device.size()), device.data(),
                          static_cast<int>(p.firmware.size()), p.firmware.data(),
                          static_cast<unsigned long>(p.seq), static_cast<long long>(p.unix_s),
                          static_cast<long long>(p.uptime_ms),
                          static_cast<double>(r.temperature.value), static_cast<double>(r.humidity.value),
                          static_cast<double>(r.pressure.value), static_cast<double>(r.gas.value),
                          zamb_json.data(), mlp_json.data());
    } else {
        const std::string_view err = to_string(p.result.error());
        n = std::snprintf(out.data(), out.size(),
                          R"({"device":"%.*s","fw":"%.*s","seq":%lu,"t":%lld,"uptime_ms":%lld,"ok":false,)"
                          R"("error":"%.*s","zambretti":%s,"forecast":%s})",
                          static_cast<int>(device.size()), device.data(),
                          static_cast<int>(p.firmware.size()), p.firmware.data(),
                          static_cast<unsigned long>(p.seq), static_cast<long long>(p.unix_s),
                          static_cast<long long>(p.uptime_ms),
                          static_cast<int>(err.size()), err.data(), zamb_json.data(), mlp_json.data());
    }
    if (n < 0 || static_cast<std::size_t>(n) >= out.size()) return std::nullopt;
    return std::string_view{out.data(), static_cast<std::size_t>(n)};
}

}  // namespace wx
