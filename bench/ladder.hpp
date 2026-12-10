// Optimization ladder implementations (Steps 1-5 and Step 7 int8) for Chart B & Chart D.
//
// Slow and experimental variants live here in bench/, never in lib/core/.
// Step 4 calls lib/core's wx::MlpForecaster directly; Step 5 is hand-written C
// loops over raw arrays (the zero-overhead check).
#pragma once

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

#include <wx/dense.hpp>
#include <wx/features.hpp>
#include <wx/forecaster.hpp>
#include <wx/mlp.hpp>
#include <wx/weights.hpp>

namespace wx::bench {

template <std::size_t H>
struct ModelWeightsView {
    std::span<const float, H * kNumFeatures> w1;
    std::span<const float, H> b1;
    std::span<const float, H * H> w2;
    std::span<const float, H> b2;
    std::span<const float, 3 * H> w3;
    std::span<const float, 3> b3;
};

// ---------------------------------------------------------------- Step 1: vector<vector<double>> per call
template <std::size_t H>
struct Step1VecDouble {
    ModelWeightsView<H> w;

    [[nodiscard]] Forecast forward_features(const FeatureVec& raw) const {
        std::vector<double> x(kNumFeatures);
        for (std::size_t i = 0; i < kNumFeatures; ++i) {
            x[i] = (static_cast<double>(raw[i]) - static_cast<double>(weights::kFeatureMean[i])) *
                   static_cast<double>(weights::kFeatureInvStd[i]);
        }

        auto run_layer = [](const std::vector<double>& in, std::span<const float> wf,
                            std::span<const float> bf, std::size_t in_dim, std::size_t out_dim, bool use_relu) {
            std::vector<std::vector<double>> mat(out_dim, std::vector<double>(in_dim));
            for (std::size_t o = 0; o < out_dim; ++o) {
                for (std::size_t i = 0; i < in_dim; ++i) {
                    mat[o][i] = static_cast<double>(wf[o * in_dim + i]);
                }
            }
            std::vector<double> out(out_dim, 0.0);
            for (std::size_t o = 0; o < out_dim; ++o) {
                double acc = 0.0;
                for (std::size_t i = 0; i < in_dim; ++i) {
                    acc += mat[o][i] * in[i];
                }
                acc += static_cast<double>(bf[o]);
                if (use_relu && acc < 0.0) acc = 0.0;
                out[o] = acc;
            }
            return out;
        };

        auto h1 = run_layer(x, w.w1, w.b1, kNumFeatures, H, true);
        auto h2 = run_layer(h1, w.w2, w.b2, H, H, true);
        auto out = run_layer(h2, w.w3, w.b3, H, 3, false);

        const double clamped = std::clamp(out[0], -60.0, 60.0);
        const float prob = static_cast<float>(1.0 / (1.0 + std::exp(-clamped)));
        return {
            .rain_prob = prob,
            .temp_6h = Temperature{static_cast<float>(out[1])},
            .pressure_6h = Pressure{static_cast<float>(out[2])},
        };
    }
};

// ---------------------------------------------------------------- Step 2: vector<vector<float>> per call
template <std::size_t H>
struct Step2VecFloat {
    ModelWeightsView<H> w;

    [[nodiscard]] Forecast forward_features(const FeatureVec& raw) const {
        std::vector<float> x(kNumFeatures);
        for (std::size_t i = 0; i < kNumFeatures; ++i) {
            x[i] = (raw[i] - weights::kFeatureMean[i]) * weights::kFeatureInvStd[i];
        }

        auto run_layer = [](const std::vector<float>& in, std::span<const float> wf,
                            std::span<const float> bf, std::size_t in_dim, std::size_t out_dim, bool use_relu) {
            std::vector<std::vector<float>> mat(out_dim, std::vector<float>(in_dim));
            for (std::size_t o = 0; o < out_dim; ++o) {
                for (std::size_t i = 0; i < in_dim; ++i) {
                    mat[o][i] = wf[o * in_dim + i];
                }
            }
            std::vector<float> out(out_dim, 0.0f);
            for (std::size_t o = 0; o < out_dim; ++o) {
                float acc = 0.0f;
                for (std::size_t i = 0; i < in_dim; ++i) {
                    acc += mat[o][i] * in[i];
                }
                acc += bf[o];
                if (use_relu && acc < 0.0f) acc = 0.0f;
                out[o] = acc;
            }
            return out;
        };

        auto h1 = run_layer(x, w.w1, w.b1, kNumFeatures, H, true);
        auto h2 = run_layer(h1, w.w2, w.b2, H, H, true);
        auto out = run_layer(h2, w.w3, w.b3, H, 3, false);

        return {
            .rain_prob = sigmoid(out[0]),
            .temp_6h = Temperature{out[1]},
            .pressure_6h = Pressure{out[2]},
        };
    }
};

// ---------------------------------------------------------------- Step 3: contiguous row-major, allocated once
template <std::size_t H>
struct Step3ContiguousFloat {
    std::vector<float> w1, b1, w2, b2, w3, b3;
    mutable std::vector<float> x_buf, h1_buf, h2_buf, out_buf;

    explicit Step3ContiguousFloat(ModelWeightsView<H> w)
        : w1(w.w1.begin(), w.w1.end()),
          b1(w.b1.begin(), w.b1.end()),
          w2(w.w2.begin(), w.w2.end()),
          b2(w.b2.begin(), w.b2.end()),
          w3(w.w3.begin(), w.w3.end()),
          b3(w.b3.begin(), w.b3.end()),
          x_buf(kNumFeatures),
          h1_buf(H),
          h2_buf(H),
          out_buf(3) {}

    [[nodiscard]] Forecast forward_features(const FeatureVec& raw) const noexcept {
        for (std::size_t i = 0; i < kNumFeatures; ++i) {
            x_buf[i] = (raw[i] - weights::kFeatureMean[i]) * weights::kFeatureInvStd[i];
        }
        auto gemv = [](const std::vector<float>& in, const std::vector<float>& wf, const std::vector<float>& bf,
                       std::vector<float>& out, std::size_t in_dim, std::size_t out_dim, bool use_relu) {
            for (std::size_t o = 0; o < out_dim; ++o) {
                const std::size_t row = o * in_dim;
                float acc = 0.0f;
                for (std::size_t i = 0; i < in_dim; ++i) {
                    acc += wf[row + i] * in[i];
                }
                acc += bf[o];
                if (use_relu && acc < 0.0f) acc = 0.0f;
                out[o] = acc;
            }
        };
        gemv(x_buf, w1, b1, h1_buf, kNumFeatures, H, true);
        gemv(h1_buf, w2, b2, h2_buf, H, H, true);
        gemv(h2_buf, w3, b3, out_buf, H, 3, false);
        return {
            .rain_prob = sigmoid(out_buf[0]),
            .temp_6h = Temperature{out_buf[1]},
            .pressure_6h = Pressure{out_buf[2]},
        };
    }
};

// ---------------------------------------------------------------- Step 4: lib/core Dense<In, Out> (idiomatic C++)
template <std::size_t H>
[[nodiscard]] constexpr MlpForecaster<H, H> make_step4(ModelWeightsView<H> w) noexcept {
    return MlpForecaster<H, H>{
        .feature_mean = weights::kFeatureMean,
        .feature_inv_std = weights::kFeatureInvStd,
        .l1 = {w.w1, w.b1},
        .l2 = {w.w2, w.b2},
        .l3 = {w.w3, w.b3},
    };
}

// ---------------------------------------------------------------- Step 5: hand-written C loops over raw pointers
template <std::size_t H>
[[nodiscard]] inline Forecast step5_raw_c_forward(const float* raw, const float* mean, const float* inv_std,
                                                  const float* w1, const float* b1, const float* w2, const float* b2,
                                                  const float* w3, const float* b3) noexcept {
    float x[kNumFeatures];
    for (std::size_t i = 0; i < kNumFeatures; ++i) {
        x[i] = (raw[i] - mean[i]) * inv_std[i];
    }

    float h1[H];
    for (std::size_t o = 0; o < H; ++o) {
        const float* row = w1 + o * kNumFeatures;
        float acc = 0.0f;
        for (std::size_t i = 0; i < kNumFeatures; ++i) {
            acc += row[i] * x[i];
        }
        acc += b1[o];
        h1[o] = acc > 0.0f ? acc : 0.0f;
    }

    float h2[H];
    for (std::size_t o = 0; o < H; ++o) {
        const float* row = w2 + o * H;
        float acc = 0.0f;
        for (std::size_t i = 0; i < H; ++i) {
            acc += row[i] * h1[i];
        }
        acc += b2[o];
        h2[o] = acc > 0.0f ? acc : 0.0f;
    }

    float out[3];
    for (std::size_t o = 0; o < 3; ++o) {
        const float* row = w3 + o * H;
        float acc = 0.0f;
        for (std::size_t i = 0; i < H; ++i) {
            acc += row[i] * h2[i];
        }
        out[o] = acc + b3[o];
    }

    return {
        .rain_prob = sigmoid(out[0]),
        .temp_6h = Temperature{out[1]},
        .pressure_6h = Pressure{out[2]},
    };
}

// ---------------------------------------------------------------- Step 7: int8 quantized weights via same Dense<>
template <std::size_t N>
struct QuantizedTensor {
    std::array<std::int8_t, N> data{};
    float scale = 1.0f;
};

template <std::size_t N>
[[nodiscard]] inline QuantizedTensor<N> quantize_int8(std::span<const float, N> src) noexcept {
    float max_abs = 0.0f;
    for (float v : src) {
        max_abs = std::max(max_abs, std::fabs(v));
    }
    const float scale = (max_abs > 0.0f) ? (max_abs / 127.0f) : 1.0f;
    const float inv_scale = 1.0f / scale;

    QuantizedTensor<N> q{.scale = scale};
    for (std::size_t i = 0; i < N; ++i) {
        const float scaled = std::clamp(std::round(src[i] * inv_scale), -127.0f, 127.0f);
        q.data[i] = static_cast<std::int8_t>(scaled);
    }
    return q;
}

template <std::size_t H>
struct Step7Int8Model {
    QuantizedTensor<H * kNumFeatures> q1;
    QuantizedTensor<H * H> q2;
    QuantizedTensor<3 * H> q3;
    ModelWeightsView<H> orig;

    explicit Step7Int8Model(ModelWeightsView<H> w)
        : q1(quantize_int8(w.w1)), q2(quantize_int8(w.w2)), q3(quantize_int8(w.w3)), orig(w) {}

    [[nodiscard]] MlpForecaster<H, H, std::int8_t> view() const noexcept {
        return MlpForecaster<H, H, std::int8_t>{
            .feature_mean = weights::kFeatureMean,
            .feature_inv_std = weights::kFeatureInvStd,
            .l1 = {q1.data, orig.b1, q1.scale},
            .l2 = {q2.data, orig.b2, q2.scale},
            .l3 = {q3.data, orig.b3, q3.scale},
        };
    }
};

}  // namespace wx::bench
