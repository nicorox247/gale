/// @file
/// @brief Common forecast input/output types, the `Forecaster` concept, and
/// the Zambretti adapter.
///
/// Every model (Persistence, Zambretti, Linear, MLP) satisfies `Forecaster`
/// with zero runtime dispatch overhead (checked at compile time via
/// concepts).
#pragma once

#include <concepts>
#include <cstdint>

#include "units.hpp"
#include "zambretti.hpp"

namespace wx {

/// @brief Everything a `Forecaster` needs to predict 6 hours ahead: the
/// current and historical (3h/6h-ago) sea-level pressure and temperature,
/// current humidity, and the time.
struct ForecastInput {
    Pressure pressure_now{};     ///< Current sea-level pressure, hPa.
    Pressure pressure_3h{};      ///< Sea-level pressure 3 hours ago, hPa.
    Pressure pressure_6h{};      ///< Sea-level pressure 6 hours ago, hPa.
    Temperature temp_now{};      ///< Current temperature, degC.
    Temperature temp_3h{};       ///< Temperature 3 hours ago, degC.
    RelHumidity humidity_now{};  ///< Current relative humidity, percent (0..100).
    RelHumidity humidity_3h{};   ///< Relative humidity 3 hours ago, percent (0..100).
    std::int64_t unix_s{};       ///< UTC Unix timestamp (seconds) of "now".
};

/// @brief A model's 6-hour-ahead prediction.
struct Forecast {
    float rain_prob{};         ///< Probability of >= 0.01 in rain over the next 6 h, in [0, 1].
    Temperature temp_6h{};     ///< Predicted temperature at t + 6 h, degC.
    Pressure pressure_6h{};    ///< Predicted sea-level pressure at t + 6 h, hPa.
};

/// @brief Any type with a `predict(const ForecastInput&) -> Forecast` method.
///
/// Satisfied by `PersistenceForecaster`, `ZambrettiForecaster`,
/// `LinearForecaster`, and `MlpForecaster` — all interchangeable through this
/// concept with zero runtime dispatch cost.
template <class T>
concept Forecaster = requires(const T& model, const ForecastInput& input) {
    { model.predict(input) } -> std::same_as<Forecast>;
};

/// @brief Adapts the 1915 Zambretti barometer rule (`zambretti()`) to the
/// `Forecaster` concept.
///
/// Per `DECISIONS.md` D-008, letters 'N'..'Z' count as predicting rain
/// (1.0f); temperature and pressure fall back to persistence (Zambretti is
/// scored on rain only).
struct ZambrettiForecaster {
    /// @brief Runs `zambretti()` on `in` and maps the letter to a rain
    /// probability (1.0 or 0.0); temperature/pressure predictions fall back
    /// to persistence.
    [[nodiscard]] constexpr Forecast predict(const ForecastInput& in) const noexcept {
        const auto month = month_from_unix(in.unix_s).value_or(std::chrono::January);
        const PressureTrend trend = classify_trend(in.pressure_now - in.pressure_3h);
        const ZambrettiForecast z = zambretti(in.pressure_now, trend, month);
        const float rain = z.letter >= 'N' ? 1.0f : 0.0f;
        return {.rain_prob = rain, .temp_6h = in.temp_now, .pressure_6h = in.pressure_now};
    }
};

static_assert(Forecaster<ZambrettiForecaster>);

}  // namespace wx
