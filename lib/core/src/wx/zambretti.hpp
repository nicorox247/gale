/// @file
/// @brief The Zambretti forecaster: a 1915 rule for forecasting from a
/// barometer.
///
/// Our Tier 0 baseline: what the neural network has to beat. Inputs are the
/// sea-level pressure, its 3-hour trend and the month (summer shifts the
/// scale). Output is one of 26 forecasts, lettered A (settled fine) to Z
/// (stormy, much rain).
///
/// The tables and the scale (950-1050 hPa in 22 steps, +/-7% in summer)
/// follow the widely used published version of the algorithm. The classic
/// wind-direction adjustment is left out: we have no wind sensor.
#pragma once

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "reading.hpp"
#include "ring_buffer.hpp"
#include "units.hpp"

namespace wx {

/// @brief Direction of the 3-hour pressure trend, as classified by
/// `classify_trend()`.
enum class PressureTrend : std::uint8_t { Falling, Steady, Rising };

/// @brief Change over 3 hours beyond which the pressure counts as moving.
inline constexpr PressureDelta kTrendThreshold{1.6f};

/// @brief Classifies a 3-hour pressure change against `kTrendThreshold`.
[[nodiscard]] constexpr PressureTrend classify_trend(PressureDelta change_3h) noexcept {
    if (change_3h > kTrendThreshold) return PressureTrend::Rising;
    if (change_3h < -kTrendThreshold) return PressureTrend::Falling;
    return PressureTrend::Steady;
}

/// @brief The lowercase name of `t` ("falling", "steady", "rising").
[[nodiscard]] constexpr std::string_view to_string(PressureTrend t) noexcept {
    switch (t) {
        case PressureTrend::Falling: return "falling";
        case PressureTrend::Steady: return "steady";
        case PressureTrend::Rising: return "rising";
    }
    return "unknown";
}

/// @brief The result of `zambretti()`: one of the 26 lettered forecasts.
struct ZambrettiForecast {
    char letter = 'A';          ///< 'A' (settled fine) .. 'Z' (stormy, much rain).
    std::string_view text;      ///< Human-readable forecast, e.g. "Fine weather".
    bool exceptional = false;   ///< True if the sea-level pressure fell outside the 950-1050 hPa scale.
};

namespace zambretti_detail {

inline constexpr std::array<std::string_view, 26> kText{
    "Settled fine",          "Fine weather",
    "Becoming fine",         "Fine, becoming less settled",
    "Fine, possible showers", "Fairly fine, improving",
    "Fairly fine, possible showers early", "Fairly fine, showery later",
    "Showery early, improving", "Changeable, mending",
    "Fairly fine, showers likely", "Rather unsettled clearing later",
    "Unsettled, probably improving", "Showery, bright intervals",
    "Showery, becoming less settled", "Changeable, some rain",
    "Unsettled, short fine intervals", "Unsettled, rain later",
    "Unsettled, some rain",  "Mostly very unsettled",
    "Occasional rain, worsening", "Rain at times, very unsettled",
    "Rain at frequent intervals", "Rain, very unsettled",
    "Stormy, may improve",   "Stormy, much rain",
};

// Index = step on the pressure scale (0 = 950 hPa ... 21 = 1050 hPa);
// value = forecast (index into kText).
using Options = std::array<std::uint8_t, 22>;
inline constexpr Options kRising{25, 25, 25, 24, 24, 19, 16, 12, 11, 9, 8, 6, 5, 2, 1, 1, 0, 0, 0, 0, 0, 0};
inline constexpr Options kSteady{25, 25, 25, 25, 25, 25, 23, 23, 22, 18, 15, 13, 10, 4, 1, 1, 0, 0, 0, 0, 0, 0};
inline constexpr Options kFalling{25, 25, 25, 25, 25, 25, 25, 25, 23, 23, 21, 20, 17, 14, 7, 3, 1, 1, 1, 0, 0, 0};

inline constexpr float kBottomHpa = 950.0f;
inline constexpr float kTopHpa = 1050.0f;
inline constexpr float kRangeHpa = kTopHpa - kBottomHpa;
inline constexpr float kStepHpa = kRangeHpa / 22.0f;
inline constexpr float kSummerShift = 0.07f * kRangeHpa;

}  // namespace zambretti_detail

/// @brief The 1915 Zambretti rule: sea-level pressure, its 3-hour trend, and
/// the month, mapped to one of 26 lettered forecasts.
/// @param sea_level Current sea-level pressure (see `to_sea_level()`).
/// @param trend The 3-hour pressure trend (see `classify_trend()`).
/// @param month The local month; April-September counts as summer (northern
/// hemisphere), shifting the pressure scale by `kSummerShift`.
[[nodiscard]] constexpr ZambrettiForecast zambretti(Pressure sea_level, PressureTrend trend,
                                                    std::chrono::month month) noexcept {
    namespace zd = zambretti_detail;
    float p = sea_level.value;
    const bool summer = month >= std::chrono::April && month <= std::chrono::September;
    if (summer && trend == PressureTrend::Rising) p += zd::kSummerShift;
    if (summer && trend == PressureTrend::Falling) p -= zd::kSummerShift;

    const float steps = (p - zd::kBottomHpa) / zd::kStepHpa;
    std::size_t option = 0;
    bool exceptional = false;
    if (steps < 0.0f) {
        exceptional = true;
    } else if (steps >= 22.0f) {
        option = 21;
        exceptional = p > zd::kTopHpa;  // exactly the top of the scale is the last ordinary step
    } else {
        option = static_cast<std::size_t>(steps);  // steps >= 0, so truncation is floor
    }

    const zd::Options& options = trend == PressureTrend::Rising    ? zd::kRising
                                 : trend == PressureTrend::Falling ? zd::kFalling
                                                                   : zd::kSteady;
    const std::uint8_t forecast = options[option];
    return {.letter = static_cast<char>('A' + forecast), .text = zd::kText[forecast], .exceptional = exceptional};
}

/// @brief Converts station pressure to sea-level pressure, International
/// Standard Atmosphere (no temperature term: the BME680's own heating would
/// bias it).
/// @param station The raw pressure reading at the sensor.
/// @param altitude The sensor's elevation above mean sea level.
[[nodiscard]] inline Pressure to_sea_level(Pressure station, Altitude altitude) noexcept {
    const float ratio = 1.0f - 0.0065f * altitude.value / 288.15f;
    return Pressure{station.value * std::pow(ratio, -5.255f)};
}

/// @brief Pressure now minus pressure `slots_back` samples ago.
/// @return `std::nullopt` if either reading is missing: a gap is never
/// treated as "no change".
template <std::size_t N>
[[nodiscard]] constexpr std::optional<PressureDelta> pressure_change(const StaticRingBuffer<Reading, N>& history,
                                                                     std::size_t slots_back) noexcept {
    const std::optional<Reading> now = history.back(0);
    const std::optional<Reading> then = history.back(slots_back);
    if (!now || !then) return std::nullopt;
    return now->pressure - then->pressure;
}

/// @brief The calendar month of a Unix time.
/// @return `std::nullopt` while the clock is unsynced (`unix_s <= 0`).
[[nodiscard]] constexpr std::optional<std::chrono::month> month_from_unix(std::int64_t unix_s) noexcept {
    if (unix_s <= 0) return std::nullopt;
    const std::chrono::sys_seconds t{std::chrono::seconds{unix_s}};
    return std::chrono::year_month_day{std::chrono::floor<std::chrono::days>(t)}.month();
}

}  // namespace wx
