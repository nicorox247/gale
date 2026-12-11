// Common forecast input/output types, the Forecaster concept, and Zambretti adapter.
//
// Every model (Persistence, Zambretti, Linear, MLP) satisfies Forecaster with
// zero runtime dispatch overhead (checked at compile time via concepts).
#pragma once

#include <concepts>
#include <cstdint>

#include "units.hpp"
#include "zambretti.hpp"

namespace wx {

struct ForecastInput {
    Pressure pressure_now{};  // sea-level pressure (hPa)
    Pressure pressure_3h{};
    Pressure pressure_6h{};
    Temperature temp_now{};   // degrees Celsius
    Temperature temp_3h{};
    RelHumidity humidity_now{};  // percent (0..100)
    RelHumidity humidity_3h{};
    std::int64_t unix_s{};    // UTC Unix timestamp (seconds)
};

struct Forecast {
    float rain_prob{};         // probability of >= 0.01 in rain over next 6 h, in [0, 1]
    Temperature temp_6h{};     // predicted temperature at t + 6 h (degC)
    Pressure pressure_6h{};    // predicted sea-level pressure at t + 6 h (hPa)
};

template <class T>
concept Forecaster = requires(const T& model, const ForecastInput& input) {
    { model.predict(input) } -> std::same_as<Forecast>;
};

// Adapts the 1915 Zambretti barometer rule to the Forecaster concept.
// Per DECISIONS.md D-008, letters 'N'..'Z' count as predicting rain (1.0f);
// temperature and pressure fall back to persistence (Zambretti is scored on rain only).
struct ZambrettiForecaster {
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
