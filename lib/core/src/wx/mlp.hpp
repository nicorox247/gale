/// @file
/// @brief `MlpForecaster<H1, H2>` and `LinearForecaster`, built from
/// `Dense<In, Out>`.
///
/// Both satisfy the `Forecaster` concept with zero heap allocation and
/// `constexpr` weights. `LinearForecaster` is the exact same `Dense`
/// template with no hidden layer.
#pragma once

#include <array>
#include <cstddef>
#include <span>

#include "dense.hpp"
#include "features.hpp"
#include "forecaster.hpp"
#include "weights.hpp"

namespace wx {

/// @brief A `kNumFeatures -> H1 -> H2 -> 3` multi-layer perceptron forecaster
/// (ReLU hidden layers, linear output), satisfying `Forecaster`.
/// @tparam H1 Width of the first hidden layer.
/// @tparam H2 Width of the second hidden layer.
/// @tparam WeightScalar Weight element type; see `Dense`.
template <std::size_t H1, std::size_t H2, class WeightScalar = float>
struct MlpForecaster {
    std::span<const float, kNumFeatures> feature_mean;     ///< Per-feature training-set mean, for normalization.
    std::span<const float, kNumFeatures> feature_inv_std;  ///< Per-feature `1 / stddev`, for normalization.
    Dense<kNumFeatures, H1, WeightScalar> l1;  ///< Input -> first hidden layer.
    Dense<H1, H2, WeightScalar> l2;            ///< First -> second hidden layer.
    Dense<H2, 3, WeightScalar> l3;             ///< Second hidden layer -> 3 outputs.

    /// @brief Normalizes `raw`, then runs it through both ReLU hidden layers
    /// and the linear output layer.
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

    /// @brief Builds the feature vector from `in` (see `extract_features()`),
    /// then forecasts.
    [[nodiscard]] inline Forecast predict(const ForecastInput& in) const noexcept {
        return forward_features(extract_features(in));
    }
};

/// @brief A `kNumFeatures -> 3` single `Dense` layer forecaster (no hidden
/// layer, no activation), satisfying `Forecaster`. The "is a hidden layer
/// worth it?" baseline against `MlpForecaster`.
/// @tparam WeightScalar Weight element type; see `Dense`.
template <class WeightScalar = float>
struct LinearForecaster {
    std::span<const float, kNumFeatures> feature_mean;     ///< Per-feature training-set mean, for normalization.
    std::span<const float, kNumFeatures> feature_inv_std;  ///< Per-feature `1 / stddev`, for normalization.
    Dense<kNumFeatures, 3, WeightScalar> l1;  ///< Input -> 3 outputs, directly.

    /// @brief Normalizes `raw`, then runs it through the single linear layer.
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

    /// @copydoc MlpForecaster::predict
    [[nodiscard]] inline Forecast predict(const ForecastInput& in) const noexcept {
        return forward_features(extract_features(in));
    }
};

/// @brief The live model: a `12 -> 32 -> 32 -> 3` MLP with full-precision
/// weights, built by `make_mlp32()`.
using Mlp32 = MlpForecaster<32, 32>;
static_assert(Forecaster<Mlp32>);
static_assert(Forecaster<LinearForecaster<>>);

/// @brief Builds the live `Mlp32`, referencing the trained weights in
/// `weights.hpp` (no copy: the returned object's spans point at those
/// `constexpr` arrays).
[[nodiscard]] constexpr Mlp32 make_mlp32() noexcept {
    return Mlp32{
        .feature_mean = weights::kFeatureMean,
        .feature_inv_std = weights::kFeatureInvStd,
        .l1 = {weights::mlp32::kW1, weights::mlp32::kB1},
        .l2 = {weights::mlp32::kW2, weights::mlp32::kB2},
        .l3 = {weights::mlp32::kW3, weights::mlp32::kB3},
    };
}

/// @brief Builds the `LinearForecaster` baseline, referencing the trained
/// weights in `weights.hpp`.
[[nodiscard]] constexpr LinearForecaster<> make_linear() noexcept {
    return LinearForecaster<>{
        .feature_mean = weights::kFeatureMean,
        .feature_inv_std = weights::kFeatureInvStd,
        .l1 = {weights::linear::kW1, weights::linear::kB1},
    };
}

}  // namespace wx
