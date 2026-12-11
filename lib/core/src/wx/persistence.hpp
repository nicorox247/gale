/// @file
/// @brief `PersistenceForecaster`: the "next 6 h look like now" baseline —
/// the yardstick every other model (Zambretti, Linear, MLP) is measured
/// against in Chart A.
#pragma once

#include "forecaster.hpp"
#include "weights.hpp"

namespace wx {

/// @brief Predicts rain at the training set's base rate, and "no change"
/// for temperature and pressure.
struct PersistenceForecaster {
    float rain_base_rate = weights::kRainBaseRate;  ///< Fraction of 6h windows with rain in the training data.

    /// @brief "The next 6 h look like now": rain at `rain_base_rate`,
    /// temperature and pressure unchanged.
    [[nodiscard]] constexpr Forecast predict(const ForecastInput& in) const noexcept {
        return {
            .rain_prob = rain_base_rate,
            .temp_6h = in.temp_now,
            .pressure_6h = in.pressure_now,
        };
    }
};

static_assert(Forecaster<PersistenceForecaster>);

}  // namespace wx
