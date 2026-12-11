/// @file
/// @brief Feature extraction and normalization for the 6-hour weather
/// forecaster.
///
/// Mirrors `train/features.py`'s `compute_features` identically in
/// single-precision float so host tests, the 2025 backtest, and the
/// ESP32-S3 produce the exact same 12-element input vector from raw sensor
/// readings.
#pragma once

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <numbers>
#include <optional>

#include "forecaster.hpp"
#include "reading.hpp"
#include "ring_buffer.hpp"
#include "units.hpp"
#include "zambretti.hpp"

namespace wx {

/// @brief The fixed number of inputs every forecaster takes (see
/// `extract_features()` for what each of the 12 means).
inline constexpr std::size_t kNumFeatures = 12;
/// @brief The 12-element raw (unnormalized) feature vector a `Forecaster`
/// consumes.
using FeatureVec = std::array<float, kNumFeatures>;

/// @brief Magnus-Tetens dewpoint approximation (Alduchov & Eskridge 1996:
/// b = 17.625, c = 243.04).
///
/// Computed from temperature and humidity rather than read from a sensor:
/// the BME680 has no separate dewpoint sensor, and this guarantees exact
/// parity between the Python training pipeline and this C++ implementation.
[[nodiscard]] inline Temperature dewpoint(Temperature temp, RelHumidity rh) noexcept {
    constexpr float kB = 17.625f;
    constexpr float kC = 243.04f;
    const float t = temp.value;
    const float h = std::clamp(rh.value, 1.0f, 100.0f);
    const float gamma = std::log(h / 100.0f) + (kB * t) / (kC + t);
    return Temperature{(kC * gamma) / (kB - gamma)};
}

/// @brief Computes the 12 raw features from a `ForecastInput` (`DECISIONS.md`
/// D-007): sea-level pressure now/3h-delta/6h-delta, temperature, humidity,
/// dewpoint depression, 3h temperature/humidity deltas, and sin/cos encodings
/// of hour-of-day and day-of-year.
[[nodiscard]] inline FeatureVec extract_features(const ForecastInput& in) noexcept {
    const float dp_3h = (in.pressure_now - in.pressure_3h).value;
    const float dp_6h = (in.pressure_now - in.pressure_6h).value;
    const float dew_dep = (in.temp_now - dewpoint(in.temp_now, in.humidity_now)).value;
    const float dt_3h = (in.temp_now - in.temp_3h).value;
    const float drh_3h = (in.humidity_now - in.humidity_3h).value;

    const std::chrono::sys_seconds ts{std::chrono::seconds{in.unix_s}};
    const auto day_floor = std::chrono::floor<std::chrono::days>(ts);
    const std::chrono::year_month_day ymd{day_floor};
    const auto jan1 = std::chrono::sys_days{ymd.year() / std::chrono::January / std::chrono::day{1}};
    const auto tod = std::chrono::hh_mm_ss{ts - day_floor};

    const float hour_frac = static_cast<float>(tod.hours().count()) +
                            static_cast<float>(tod.minutes().count()) / 60.0f;
    const float doy = static_cast<float>((day_floor - jan1).count());  // 0..365

    constexpr float kTwoPi = 2.0f * std::numbers::pi_v<float>;
    const float hour_angle = kTwoPi * hour_frac / 24.0f;
    const float doy_angle = kTwoPi * doy / 365.25f;

    return {
        in.pressure_now.value,
        dp_3h,
        dp_6h,
        in.temp_now.value,
        in.humidity_now.value,
        dew_dep,
        dt_3h,
        drh_3h,
        std::sin(hour_angle),
        std::cos(hour_angle),
        std::sin(doy_angle),
        std::cos(doy_angle),
    };
}

/// @brief Standardizes `raw` to zero mean, unit variance: `(raw - mean) * inv_std`,
/// element-wise, using the training set's statistics.
[[nodiscard]] constexpr FeatureVec normalize_features(const FeatureVec& raw, const FeatureVec& mean,
                                                      const FeatureVec& inv_std) noexcept {
    FeatureVec out{};
    for (std::size_t i = 0; i < kNumFeatures; ++i) {
        out[i] = (raw[i] - mean[i]) * inv_std[i];
    }
    return out;
}

/// @brief Builds a `ForecastInput` from the board's ring buffer.
/// @param history The sample history; only the slots at `0`, `slots_3h`, and
/// `slots_6h` steps back are read.
/// @param altitude The station's elevation, for `to_sea_level()`.
/// @param slots_3h How many ring-buffer slots back is "3 hours ago" at the
/// current sample period.
/// @param slots_6h How many ring-buffer slots back is "6 hours ago".
/// @param unix_s The current UTC Unix timestamp.
/// @return `std::nullopt` if any required slot (now, 3 h ago, 6 h ago) is
/// missing or the clock is unsynced (`unix_s <= 0`).
template <std::size_t N>
[[nodiscard]] inline std::optional<ForecastInput> make_forecast_input(const StaticRingBuffer<Reading, N>& history,
                                                                      Altitude altitude, std::size_t slots_3h,
                                                                      std::size_t slots_6h,
                                                                      std::int64_t unix_s) noexcept {
    if (unix_s <= 0) return std::nullopt;
    const auto now = history.back(0);
    const auto ago3 = history.back(slots_3h);
    const auto ago6 = history.back(slots_6h);
    if (!now || !ago3 || !ago6) return std::nullopt;

    return ForecastInput{
        .pressure_now = to_sea_level(now->pressure, altitude),
        .pressure_3h = to_sea_level(ago3->pressure, altitude),
        .pressure_6h = to_sea_level(ago6->pressure, altitude),
        .temp_now = now->temperature,
        .temp_3h = ago3->temperature,
        .humidity_now = now->humidity,
        .humidity_3h = ago3->humidity,
        .unix_s = unix_s,
    };
}

}  // namespace wx
