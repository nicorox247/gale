// Multi-layer perceptron (MLP) and linear forecasters built from Dense<In, Out>.
//
// Both satisfy the Forecaster concept with zero heap allocation and constexpr
// weights. LinearForecaster is the exact same Dense template with no hidden layer.
#pragma once

#include <array>
#include <cstddef>
#include <span>

#include "dense.hpp"
#include "features.hpp"
#include "forecaster.hpp"
#include "weights.hpp"

namespace wx {

template <std::size_t H1, std::size_t H2, class WeightScalar = float>
struct MlpForecaster {
    std::span<const float, kNumFeatures> feature_mean;
    std::span<const float, kNumFeatures> feature_inv_std;
    Dense<kNumFeatures, H1, WeightScalar> l1;
    Dense<H1, H2, WeightScalar> l2;
    Dense<H2, 3, WeightScalar> l3;

    [[nodiscard]] inline Forecast forward_features(const FeatureVec& raw) const noexcept {
        FeatureVec norm{};
        for (std::size_t i = 0; i < kNumFeatures; ++i) {
            norm[i] = (raw[i] - feature_mean[i]) * feature_inv_std[i];
        }
        const auto h1 = relu(l1.forward(norm));
        const auto h2 = relu(l2.forward(h1));
        const auto out = l3.forward(h2);
        return {
            .rain_prob = sigmoid(out[0]),
            .temp_6h = Temperature{out[1]},
            .pressure_6h = Pressure{out[2]},
        };
    }

    [[nodiscard]] inline Forecast predict(const ForecastInput& in) const noexcept {
        return forward_features(extract_features(in));
    }
};

template <class WeightScalar = float>
struct LinearForecaster {
    std::span<const float, kNumFeatures> feature_mean;
    std::span<const float, kNumFeatures> feature_inv_std;
    Dense<kNumFeatures, 3, WeightScalar> l1;

    [[nodiscard]] inline Forecast forward_features(const FeatureVec& raw) const noexcept {
        FeatureVec norm{};
        for (std::size_t i = 0; i < kNumFeatures; ++i) {
            norm[i] = (raw[i] - feature_mean[i]) * feature_inv_std[i];
        }
        const auto out = l1.forward(norm);
        return {
            .rain_prob = sigmoid(out[0]),
            .temp_6h = Temperature{out[1]},
            .pressure_6h = Pressure{out[2]},
        };
    }

    [[nodiscard]] inline Forecast predict(const ForecastInput& in) const noexcept {
        return forward_features(extract_features(in));
    }
};

using Mlp32 = MlpForecaster<32, 32>;
static_assert(Forecaster<Mlp32>);
static_assert(Forecaster<LinearForecaster<>>);

[[nodiscard]] constexpr Mlp32 make_mlp32() noexcept {
    return Mlp32{
        .feature_mean = weights::kFeatureMean,
        .feature_inv_std = weights::kFeatureInvStd,
        .l1 = {weights::mlp32::kW1, weights::mlp32::kB1},
        .l2 = {weights::mlp32::kW2, weights::mlp32::kB2},
        .l3 = {weights::mlp32::kW3, weights::mlp32::kB3},
    };
}

[[nodiscard]] constexpr LinearForecaster<> make_linear() noexcept {
    return LinearForecaster<>{
        .feature_mean = weights::kFeatureMean,
        .feature_inv_std = weights::kFeatureInvStd,
        .l1 = {weights::linear::kW1, weights::linear::kB1},
    };
}

}  // namespace wx
