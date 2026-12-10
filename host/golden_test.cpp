// Standalone host golden test: verifies raw sensor readings -> features -> forecast
// in C++ (lib/core) match Python/PyTorch (data/golden.csv) to < 1e-5.
#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include <wx/dense.hpp>
#include <wx/features.hpp>
#include <wx/forecaster.hpp>
#include <wx/mlp.hpp>
#include <wx/persistence.hpp>
#include <wx/units.hpp>

namespace {

// Compile-time checks on Dense, relu, and the Forecaster concept.
constexpr bool dense_constexpr_check() {
    static constexpr std::array<float, 6> kW{1.0f, 2.0f, 3.0f, -1.0f, 0.5f, 1.0f};
    static constexpr std::array<float, 2> kB{0.5f, -1.0f};
    constexpr wx::Dense<3, 2> layer{kW, kB};
    constexpr std::array<float, 3> x{1.0f, -2.0f, 3.0f};
    constexpr auto y = wx::relu(layer.forward(x));
    // y[0] = 1 - 4 + 9 + 0.5 = 6.5 -> relu = 6.5
    // y[1] = -1 - 1 + 3 - 1.0 = 0.0 -> relu = 0.0
    return y[0] == 6.5f && y[1] == 0.0f;
}
static_assert(dense_constexpr_check());
static_assert(wx::Forecaster<wx::Mlp32>);
static_assert(wx::Forecaster<wx::LinearForecaster<>>);
static_assert(wx::Forecaster<wx::PersistenceForecaster>);
static_assert(wx::Forecaster<wx::ZambrettiForecaster>);

template <wx::Forecaster F>
wx::Forecast run_forecaster(const F& model, const wx::ForecastInput& in) noexcept {
    return model.predict(in);
}

std::vector<std::string> split_csv(const std::string& line) {
    std::vector<std::string> out;
    std::stringstream ss(line);
    std::string item;
    while (std::getline(ss, item, ',')) {
        out.push_back(item);
    }
    return out;
}

}  // namespace

int main(int argc, char** argv) {
    const std::string path = (argc > 1) ? argv[1] : "data/golden.csv";
    std::ifstream in_file(path);
    if (!in_file) {
        std::cerr << "FAIL: could not open " << path << "\n";
        return 1;
    }

    std::string header;
    std::getline(in_file, header);

    const auto mlp = wx::make_mlp32();
    const auto lin = wx::make_linear();
    const wx::PersistenceForecaster pers{};
    const wx::ZambrettiForecaster zamb{};

    constexpr float kTol = 1e-5f;
    float max_feat_err = 0.0f;
    float max_mlp_rain_err = 0.0f;
    float max_mlp_temp_err = 0.0f;
    float max_mlp_pres_err = 0.0f;
    float max_lin_rain_err = 0.0f;
    float max_lin_temp_err = 0.0f;
    float max_lin_pres_err = 0.0f;

    std::size_t rows = 0;
    std::size_t failures = 0;
    std::string line;
    while (std::getline(in_file, line)) {
        if (line.empty()) continue;
        const auto cols = split_csv(line);
        if (cols.size() < 29) {
            std::cerr << "FAIL: row " << rows << " has only " << cols.size() << " columns\n";
            return 1;
        }

        const wx::ForecastInput input{
            .pressure_now = wx::Pressure{std::stof(cols[1])},
            .pressure_3h = wx::Pressure{std::stof(cols[2])},
            .pressure_6h = wx::Pressure{std::stof(cols[3])},
            .temp_now = wx::Temperature{std::stof(cols[4])},
            .temp_3h = wx::Temperature{std::stof(cols[5])},
            .humidity_now = wx::RelHumidity{std::stof(cols[6])},
            .humidity_3h = wx::RelHumidity{std::stof(cols[7])},
            .unix_s = std::stoll(cols[0]),
        };

        // 1. Check all 12 computed features from raw readings.
        const auto feats = wx::extract_features(input);
        for (std::size_t j = 0; j < wx::kNumFeatures; ++j) {
            const float expected = std::stof(cols[8 + j]);
            const float err = std::fabs(feats[j] - expected);
            max_feat_err = std::max(max_feat_err, err);
            if (err > kTol) {
                std::cerr << "FAIL row " << rows << " feat[" << j << "]: got " << feats[j]
                          << " expected " << expected << " (err=" << err << ")\n";
                ++failures;
            }
        }

        // 2. Check MLP-32 end-to-end (raw readings -> forecast).
        const wx::Forecast mlp_out = run_forecaster(mlp, input);
        const float e_mr = std::fabs(mlp_out.rain_prob - std::stof(cols[20]));
        const float e_mt = std::fabs(mlp_out.temp_6h.value - std::stof(cols[21]));
        const float e_mp = std::fabs(mlp_out.pressure_6h.value - std::stof(cols[22]));
        max_mlp_rain_err = std::max(max_mlp_rain_err, e_mr);
        max_mlp_temp_err = std::max(max_mlp_temp_err, e_mt);
        max_mlp_pres_err = std::max(max_mlp_pres_err, e_mp);
        if (e_mr > kTol || e_mt > kTol || e_mp > kTol) {
            std::cerr << "FAIL row " << rows << " mlp32: errs=(" << e_mr << ", " << e_mt << ", " << e_mp << ")\n";
            ++failures;
        }

        // 3. Check Linear end-to-end (same Dense<In, Out> with no hidden layer).
        const wx::Forecast lin_out = run_forecaster(lin, input);
        const float e_lr = std::fabs(lin_out.rain_prob - std::stof(cols[23]));
        const float e_lt = std::fabs(lin_out.temp_6h.value - std::stof(cols[24]));
        const float e_lp = std::fabs(lin_out.pressure_6h.value - std::stof(cols[25]));
        max_lin_rain_err = std::max(max_lin_rain_err, e_lr);
        max_lin_temp_err = std::max(max_lin_temp_err, e_lt);
        max_lin_pres_err = std::max(max_lin_pres_err, e_lp);
        if (e_lr > kTol || e_lt > kTol || e_lp > kTol) {
            std::cerr << "FAIL row " << rows << " linear: errs=(" << e_lr << ", " << e_lt << ", " << e_lp << ")\n";
            ++failures;
        }

        // 4. Smoke-check Persistence and Zambretti through the same concept.
        const wx::Forecast p_out = run_forecaster(pers, input);
        const wx::Forecast z_out = run_forecaster(zamb, input);
        if (p_out.temp_6h != input.temp_now || (z_out.rain_prob != 0.0f && z_out.rain_prob != 1.0f)) {
            ++failures;
        }

        ++rows;
    }

    std::cout << std::scientific << std::setprecision(2);
    std::cout << "Golden test (" << rows << " rows, tol=" << kTol << "):\n"
              << "  max feature error : " << max_feat_err << "\n"
              << "  max mlp32 error   : rain=" << max_mlp_rain_err
              << "  temp=" << max_mlp_temp_err << " C  pres=" << max_mlp_pres_err << " hPa\n"
              << "  max linear error  : rain=" << max_lin_rain_err
              << "  temp=" << max_lin_temp_err << " C  pres=" << max_lin_pres_err << " hPa\n";

    if (rows == 0 || failures > 0) {
        std::cerr << "FAILED (" << failures << " mismatches)\n";
        return 1;
    }
    std::cout << "PASS: all " << rows << " raw-to-forecast rows match PyTorch within " << kTol << "\n";
    return 0;
}
