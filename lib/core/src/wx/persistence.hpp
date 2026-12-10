// Persistence baseline ("the next 6 h look like now") — the yardstick for Chart A.
#pragma once

#include "forecaster.hpp"
#include "weights.hpp"

namespace wx {

struct PersistenceForecaster {
    float rain_base_rate = weights::kRainBaseRate;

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
