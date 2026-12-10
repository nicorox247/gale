// The neural-network forecaster: not an independent competitor to
// Zambretti, but an extension of it -- same sea-level-pressure history,
// plus humidity's own trend, the time of year/day, and Zambretti's own
// forecast rank as one of the inputs. Zambretti gives a letter with no
// notion of confidence; this is trained (ml/train.py) on Manhattan's
// historical weather record to turn that into an actual probability of
// rain, using the rest of the feature vector to correct Zambretti case by
// case rather than just repeating its call (checked in training via the
// "spread of predicted probability within a fixed Zambretti rank" metric).
//
// build_features() must produce features in exactly the order and
// definition ml/train.py's build_features() does -- lib/core/src/wx/
// nn_weights.hpp's tables assume that order, and a mismatch here is a
// silent accuracy bug, not a build error. In particular: month and hour
// come from a plain UTC breakdown of unix_s, not local time (the board has
// no timezone/DST logic, so training was deliberately done the same way --
// see the comment in ml/train.py and wx::month_from_unix in zambretti.hpp,
// which already takes this shortcut for Zambretti's own month feature).
#pragma once

#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <optional>
#include <string_view>

#include "nn_weights.hpp"
#include "reading.hpp"
#include "ring_buffer.hpp"
#include "units.hpp"
#include "zambretti.hpp"  // pressure_change, to_sea_level, month_from_unix

namespace wx {

struct NnForecast {
    std::array<float, nn_weights::kClassCount> class_probabilities{};
    std::size_t best_class = 0;
};

[[nodiscard]] constexpr std::string_view to_string(const NnForecast& f) noexcept {
    return nn_weights::kClassNames[f.best_class];
}

namespace nn_detail {

// Slots `duration` back, at `sample_period` cadence -- the same "N hours ==
// N * samples-per-hour slots" reasoning wx::config::kTrendSlots uses for
// Zambretti's 3 h window, generalized to any lag this model needs.
[[nodiscard]] constexpr std::size_t slots_for(std::chrono::seconds duration, std::chrono::seconds sample_period) noexcept {
    return static_cast<std::size_t>(duration / sample_period);
}

// The hour of day (0-23) in a plain UTC breakdown of unix_s.
[[nodiscard]] constexpr int hour_from_unix(std::int64_t unix_s) noexcept {
    const auto day_seconds = ((unix_s % 86'400) + 86'400) % 86'400;  // non-negative even for unix_s < 0
    return static_cast<int>(day_seconds / 3600);
}

// One hidden layer: out = relu(W * in + b), W row-major (OutN x InN).
template <std::size_t InN, std::size_t OutN>
constexpr void linear_relu(const std::array<float, InN>& in, const std::array<float, OutN * InN>& weights,
                            const std::array<float, OutN>& bias, std::array<float, OutN>& out) noexcept {
    for (std::size_t i = 0; i < OutN; ++i) {
        float sum = bias[i];
        for (std::size_t j = 0; j < InN; ++j) sum += weights[i * InN + j] * in[j];
        out[i] = sum > 0.0f ? sum : 0.0f;
    }
}

// The final layer: logits, no activation (softmax is applied by the caller).
template <std::size_t InN, std::size_t OutN>
constexpr void linear(const std::array<float, InN>& in, const std::array<float, OutN * InN>& weights,
                       const std::array<float, OutN>& bias, std::array<float, OutN>& out) noexcept {
    for (std::size_t i = 0; i < OutN; ++i) {
        float sum = bias[i];
        for (std::size_t j = 0; j < InN; ++j) sum += weights[i * InN + j] * in[j];
        out[i] = sum;
    }
}

}  // namespace nn_detail

// The feature vector nn_forecast() expects, in the order ml/train.py's
// build_features() produces it: sea-level pressure, its 1/2/3 h deltas,
// Zambretti's own forecast rank ('A'=0 .. 'Z'=25), temperature, humidity,
// humidity's 3 h delta, then month and hour of day each as (sin, cos).
// `zambretti` is the forecast the caller already computed this tick (e.g.
// main.cpp's zambretti_now()) -- taken as a parameter rather than
// recomputed here so the two never duplicate the same classify_trend/
// zambretti() work for one sample. Empty if the history does not yet reach
// back 3 h (same reasoning as Zambretti's kTrendAvailable), the clock has
// not synced (unix_s <= 0), or Zambretti itself has nothing yet -- all of
// which the caller's own zambretti_now() already had to resolve first.
// Not constexpr: std::sin/std::cos below aren't, same reason zambretti.hpp's
// to_sea_level (std::pow) isn't either.
template <std::size_t N>
[[nodiscard]] inline std::optional<std::array<float, nn_weights::kFeatureCount>> build_features(
    const StaticRingBuffer<Reading, N>& history, Altitude altitude, std::chrono::seconds sample_period,
    std::int64_t unix_s, const std::optional<ZambrettiForecast>& zambretti) noexcept {
    if (unix_s <= 0 || !zambretti) return std::nullopt;
    const auto month = month_from_unix(unix_s);
    if (!month) return std::nullopt;

    const std::size_t slots_1h = nn_detail::slots_for(std::chrono::hours{1}, sample_period);
    const std::size_t slots_2h = nn_detail::slots_for(std::chrono::hours{2}, sample_period);
    const std::size_t slots_3h = nn_detail::slots_for(std::chrono::hours{3}, sample_period);

    const std::optional<Reading> now = history.back(0);
    const std::optional<Reading> then_1h = history.back(slots_1h);
    const std::optional<Reading> then_2h = history.back(slots_2h);
    const std::optional<Reading> then_3h = history.back(slots_3h);
    if (!now || !then_1h || !then_2h || !then_3h) return std::nullopt;

    const float sea_level_now = to_sea_level(now->pressure, altitude).value;
    const float delta_1h = sea_level_now - to_sea_level(then_1h->pressure, altitude).value;
    const float delta_2h = sea_level_now - to_sea_level(then_2h->pressure, altitude).value;
    const float delta_3h = sea_level_now - to_sea_level(then_3h->pressure, altitude).value;
    const float zambretti_rank = static_cast<float>(zambretti->letter - 'A');
    const float humidity_delta_3h = now->humidity.value - then_3h->humidity.value;

    constexpr float kPi = std::numbers::pi_v<float>;
    const float month_angle = 2.0f * kPi * static_cast<float>(static_cast<unsigned>(*month)) / 12.0f;
    const float hour_angle = 2.0f * kPi * static_cast<float>(nn_detail::hour_from_unix(unix_s)) / 24.0f;

    return std::array<float, nn_weights::kFeatureCount>{
        sea_level_now, delta_1h, delta_2h, delta_3h, zambretti_rank,
        now->temperature.value, now->humidity.value, humidity_delta_3h,
        std::sin(month_angle), std::cos(month_angle),
        std::sin(hour_angle), std::cos(hour_angle),
    };
}

// Runs the trained MLP on an already-built feature vector (standardized
// internally with the training set's mean/std from nn_weights.hpp). Not
// constexpr: std::exp isn't, either.
[[nodiscard]] inline NnForecast nn_forecast(const std::array<float, nn_weights::kFeatureCount>& features) noexcept {
    namespace w = nn_weights;

    std::array<float, w::kFeatureCount> standardized{};
    for (std::size_t i = 0; i < w::kFeatureCount; ++i)
        standardized[i] = (features[i] - w::kFeatureMean[i]) / w::kFeatureStd[i];

    std::array<float, w::kHidden1> hidden1{};
    nn_detail::linear_relu<w::kFeatureCount, w::kHidden1>(standardized, w::kW1, w::kB1, hidden1);

    std::array<float, w::kHidden2> hidden2{};
    nn_detail::linear_relu<w::kHidden1, w::kHidden2>(hidden1, w::kW2, w::kB2, hidden2);

    std::array<float, w::kClassCount> logits{};
    nn_detail::linear<w::kHidden2, w::kClassCount>(hidden2, w::kW3, w::kB3, logits);

    // Softmax: shift by the max logit first so std::exp never overflows.
    float max_logit = logits[0];
    for (float l : logits) max_logit = l > max_logit ? l : max_logit;
    std::array<float, w::kClassCount> probabilities{};
    float sum = 0.0f;
    for (std::size_t i = 0; i < w::kClassCount; ++i) {
        probabilities[i] = std::exp(logits[i] - max_logit);
        sum += probabilities[i];
    }

    NnForecast result;
    std::size_t best = 0;
    for (std::size_t i = 0; i < w::kClassCount; ++i) {
        result.class_probabilities[i] = probabilities[i] / sum;
        if (result.class_probabilities[i] > result.class_probabilities[best]) best = i;
    }
    result.best_class = best;
    return result;
}

}  // namespace wx
