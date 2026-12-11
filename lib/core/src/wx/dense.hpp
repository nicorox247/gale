/// @file
/// @brief Compile-time-sized `Dense<In, Out>` layer and activation functions
/// (header-only, zero heap).
///
/// Dimensions `In` and `Out` live in the type so the compiler knows every
/// loop bound and can unroll and keep intermediates in registers. Weights
/// are referenced via fixed-extent `std::span` so `constexpr` weight arrays
/// stay in flash (`.rodata`) without copying, while also supporting
/// RAM-placed or int8-quantized weights.
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <concepts>
#include <cstddef>
#include <span>

namespace wx {

/// @brief A fully-connected layer: `y = weights @ x + bias`, with
/// compile-time-fixed dimensions and zero heap allocation.
/// @tparam In Input dimension.
/// @tparam Out Output dimension.
/// @tparam WeightScalar The weight element type: `float` (default) for
/// full-precision weights, or an integer type (e.g. `std::int8_t`) for
/// quantized weights scaled by `weight_scale`.
template <std::size_t In, std::size_t Out, class WeightScalar = float>
struct Dense {
    std::span<const WeightScalar, Out * In> weights;  ///< Row-major, `Out` rows of `In` weights each.
    std::span<const float, Out> bias;                  ///< One bias per output neuron.
    float weight_scale = 1.0f;  ///< Used only when `WeightScalar` is quantized (e.g. `int8_t`).

    /// @brief Computes `weights @ x + bias`.
    /// @param x The input vector, length `In`.
    /// @return The output vector, length `Out`.
    [[nodiscard]] constexpr std::array<float, Out> forward(const std::array<float, In>& x) const noexcept {
        std::array<float, Out> y{};
        for (std::size_t o = 0; o < Out; ++o) {
            const std::size_t row = o * In;
            float acc = 0.0f;
            for (std::size_t i = 0; i < In; ++i) {
                if constexpr (std::same_as<WeightScalar, float>) {
                    acc += weights[row + i] * x[i];
                } else {
                    acc += static_cast<float>(weights[row + i]) * x[i];
                }
            }
            if constexpr (std::same_as<WeightScalar, float>) {
                y[o] = acc + bias[o];
            } else {
                y[o] = acc * weight_scale + bias[o];
            }
        }
        return y;
    }
};

/// @brief Rectified linear unit, applied element-wise: `max(0, x)`.
template <std::size_t N>
[[nodiscard]] constexpr std::array<float, N> relu(std::array<float, N> x) noexcept {
    for (float& v : x) {
        if (v < 0.0f) v = 0.0f;
    }
    return x;
}

/// @brief The logistic sigmoid, `1 / (1 + exp(-x))`, used to turn the rain
/// output logit into a probability. Clamps `x` to [-60, 60] first so
/// `exp()` never overflows.
[[nodiscard]] inline float sigmoid(float x) noexcept {
    const float clamped = std::clamp(x, -60.0f, 60.0f);
    return 1.0f / (1.0f + std::exp(-clamped));
}

}  // namespace wx
