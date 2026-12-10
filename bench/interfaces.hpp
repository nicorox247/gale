// Interface dispatch variants for Chart C: virtual base vs. CRTP vs. C++20 concept.
//
// Virtual inheritance lives strictly in bench/ for measurement, never in lib/core/.
#pragma once

#include <wx/features.hpp>
#include <wx/forecaster.hpp>
#include <wx/mlp.hpp>

namespace wx::bench {

// ---------------------------------------------------------------- 1. Virtual base class
struct VirtualForecaster {
    virtual ~VirtualForecaster() = default;
    [[nodiscard]] virtual Forecast forward_features(const FeatureVec& raw) const noexcept = 0;
};

struct VirtualMlp32 final : VirtualForecaster {
    Mlp32 inner = make_mlp32();

    [[nodiscard]] Forecast forward_features(const FeatureVec& raw) const noexcept override {
        return inner.forward_features(raw);
    }
};

// ---------------------------------------------------------------- 2. CRTP
template <class Derived>
struct CrtpForecaster {
    [[nodiscard]] Forecast forward_features(const FeatureVec& raw) const noexcept {
        return static_cast<const Derived*>(this)->forward_features_impl(raw);
    }
};

struct CrtpMlp32 : CrtpForecaster<CrtpMlp32> {
    Mlp32 inner = make_mlp32();

    [[nodiscard]] Forecast forward_features_impl(const FeatureVec& raw) const noexcept {
        return inner.forward_features(raw);
    }
};

// ---------------------------------------------------------------- 3. Concept (wx::Forecaster)
template <class T>
concept FeatureForecaster = requires(const T& m, const FeatureVec& f) {
    { m.forward_features(f) } -> std::same_as<Forecast>;
};

static_assert(FeatureForecaster<Mlp32>);
static_assert(FeatureForecaster<CrtpMlp32>);

}  // namespace wx::bench
