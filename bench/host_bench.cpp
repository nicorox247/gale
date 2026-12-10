// Host benchmark harness: verifies golden parity for all ladder variants, then
// measures Steps 1-5 & 7 (sizes 32, 128, 512) and Chart C interfaces on host.
//
// Inputs are read through a volatile index so the compiler cannot constant-fold
// constexpr weights with constant inputs.
#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

#include "interfaces.hpp"
#include "ladder.hpp"
#include "weights_sweep.hpp"

namespace {

struct GoldenRow {
    wx::FeatureVec features{};
    wx::Forecast expected_mlp32{};
};

std::vector<GoldenRow> load_golden(const std::string& path) {
    std::ifstream f(path);
    if (!f) {
        std::cerr << "ERROR: cannot open " << path << "\n";
        std::exit(1);
    }
    std::string line;
    std::getline(f, line);  // header

    std::vector<GoldenRow> rows;
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::vector<std::string> c;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, ',')) c.push_back(item);
        if (c.size() < 23) continue;

        GoldenRow g{};
        for (std::size_t j = 0; j < wx::kNumFeatures; ++j) {
            g.features[j] = std::stof(c[8 + j]);
        }
        g.expected_mlp32 = {
            .rain_prob = std::stof(c[20]),
            .temp_6h = wx::Temperature{std::stof(c[21])},
            .pressure_6h = wx::Pressure{std::stof(c[22])},
        };
        rows.push_back(g);
    }
    return rows;
}

struct TimingStats {
    double median_ns{};
    double p99_ns{};
};

volatile float g_sink = 0.0f;

template <class Fn>
TimingStats benchmark_ns(Fn&& fn, const std::vector<GoldenRow>& rows, int warmup = 100, int runs = 10'000) {
    const std::size_t n = rows.size();
    for (int i = 0; i < warmup; ++i) {
        const auto out = fn(rows[static_cast<std::size_t>(i) % n].features);
        g_sink = out.rain_prob + out.temp_6h.value + out.pressure_6h.value;
    }

    std::vector<double> samples(static_cast<std::size_t>(runs));
    using clock = std::chrono::steady_clock;
    for (int i = 0; i < runs; ++i) {
        const volatile std::size_t idx = static_cast<std::size_t>(i) % n;
        const auto& feat = rows[idx].features;
        const auto t0 = clock::now();
        const auto out = fn(feat);
        const auto t1 = clock::now();
        g_sink = out.rain_prob + out.temp_6h.value + out.pressure_6h.value;
        samples[static_cast<std::size_t>(i)] =
            std::chrono::duration<double, std::nano>(t1 - t0).count();
    }

    std::sort(samples.begin(), samples.end());
    return {
        .median_ns = samples[samples.size() / 2],
        .p99_ns = samples[(samples.size() * 99) / 100],
    };
}

void write_row(std::ofstream& out, const std::string& commit, const std::string& chart, const std::string& step,
               const std::string& kind, int hidden, const TimingStats& st, const std::string& notes) {
    out << commit << ",host," << chart << "," << step << "," << kind << "," << hidden << ",-O2,"
        << std::fixed << std::setprecision(1) << st.median_ns << "," << st.p99_ns << "," << notes << "\n";
    std::cout << std::left << std::setw(26) << step << " (H=" << std::setw(3) << hidden << ", " << std::setw(8)
              << kind << "): median=" << std::right << std::setw(9) << std::fixed << std::setprecision(1)
              << st.median_ns << " ns   p99=" << std::setw(9) << st.p99_ns << " ns  " << notes << "\n";
}

template <std::size_t H>
void run_size(wx::bench::ModelWeightsView<H> w, const std::vector<GoldenRow>& rows, std::ofstream& csv,
              const std::string& commit, int runs_slow, int runs_fast) {
    const wx::bench::Step1VecDouble<H> s1{w};
    const wx::bench::Step2VecFloat<H> s2{w};
    const wx::bench::Step3ContiguousFloat<H> s3{w};
    const auto s4 = wx::bench::make_step4(w);
    const wx::bench::Step7Int8Model<H> s7_owner(w);
    const auto s7 = s7_owner.view();

    // Verify parity on size 32 before recording any numbers.
    if constexpr (H == 32) {
        auto check = [&](const char* label, auto&& fn, float tol) {
            float max_err = 0.0f;
            for (const auto& r : rows) {
                const auto p = fn(r.features);
                max_err = std::max(max_err, std::fabs(p.rain_prob - r.expected_mlp32.rain_prob));
                max_err = std::max(max_err, std::fabs(p.temp_6h.value - r.expected_mlp32.temp_6h.value));
                max_err = std::max(max_err, std::fabs(p.pressure_6h.value - r.expected_mlp32.pressure_6h.value));
            }
            if (max_err > tol) {
                std::cerr << "FAIL golden check for " << label << ": max_err=" << max_err << " > " << tol << "\n";
                std::exit(1);
            }
            std::cout << "[golden] " << std::left << std::setw(24) << label << " max_err=" << std::scientific
                      << std::setprecision(2) << max_err << "\n";
        };
        check("step1_vec_double", [&](const wx::FeatureVec& f) { return s1.forward_features(f); }, 1e-4f);
        check("step2_vec_float", [&](const wx::FeatureVec& f) { return s2.forward_features(f); }, 1e-5f);
        check("step3_contiguous_float", [&](const wx::FeatureVec& f) { return s3.forward_features(f); }, 1e-5f);
        check("step4_dense_constexpr", [&](const wx::FeatureVec& f) { return s4.forward_features(f); }, 1e-5f);
        check("step5_raw_c_loops",
              [&](const wx::FeatureVec& f) {
                  return wx::bench::step5_raw_c_forward<H>(f.data(), wx::weights::kFeatureMean.data(),
                                                           wx::weights::kFeatureInvStd.data(), w.w1.data(), w.b1.data(),
                                                           w.w2.data(), w.b2.data(), w.w3.data(), w.b3.data());
              },
              1e-5f);
        // Step 7 int8: measure quantization error honestly (no tight float32 tol).
        check("step7_int8_dense", [&](const wx::FeatureVec& f) { return s7.forward_features(f); }, 10.0f);
        std::cout << "\n";
    }

    const int h_int = static_cast<int>(H);
    write_row(csv, commit, "ladder", "step1_vec_double", "baseline", h_int,
              benchmark_ns([&](const wx::FeatureVec& f) { return s1.forward_features(f); }, rows, 20, runs_slow), "");
    write_row(csv, commit, "ladder", "step2_vec_float", "platform", h_int,
              benchmark_ns([&](const wx::FeatureVec& f) { return s2.forward_features(f); }, rows, 20, runs_slow), "");
    write_row(csv, commit, "ladder", "step3_contiguous_float", "language", h_int,
              benchmark_ns([&](const wx::FeatureVec& f) { return s3.forward_features(f); }, rows, 100, runs_fast), "");
    write_row(csv, commit, "ladder", "step4_dense_constexpr", "language", h_int,
              benchmark_ns([&](const wx::FeatureVec& f) { return s4.forward_features(f); }, rows, 100, runs_fast), "");
    write_row(csv, commit, "ladder", "step5_raw_c_loops", "language", h_int,
              benchmark_ns(
                  [&](const wx::FeatureVec& f) {
                      return wx::bench::step5_raw_c_forward<H>(f.data(), wx::weights::kFeatureMean.data(),
                                                               wx::weights::kFeatureInvStd.data(), w.w1.data(),
                                                               w.b1.data(), w.w2.data(), w.b2.data(), w.w3.data(),
                                                               w.b3.data());
                  },
                  rows, 100, runs_fast),
              "zero-overhead check");
    write_row(csv, commit, "ladder", "step7_int8_dense", "platform", h_int,
              benchmark_ns([&](const wx::FeatureVec& f) { return s7.forward_features(f); }, rows, 100, runs_fast),
              "int8 weights");
}

}  // namespace

int main(int argc, char** argv) {
    const std::string golden_path = (argc > 1) ? argv[1] : "data/golden.csv";
    const std::string out_csv = (argc > 2) ? argv[2] : "results/results.csv";
    const std::string commit = (argc > 3) ? argv[3] : "dev";

    const auto rows = load_golden(golden_path);

    std::ofstream csv(out_csv);
    if (!csv) {
        std::cerr << "ERROR: cannot write " << out_csv << "\n";
        return 1;
    }
    csv << "commit,platform,chart,step,kind,hidden,opt_level,median_ns,p99_ns,notes\n";

    std::cout << "=== Host C++ Benchmark (commit=" << commit << ", -O2) ===\n";

    const wx::bench::ModelWeightsView<32> w32{wx::weights::mlp32::kW1, wx::weights::mlp32::kB1,
                                              wx::weights::mlp32::kW2, wx::weights::mlp32::kB2,
                                              wx::weights::mlp32::kW3, wx::weights::mlp32::kB3};
    const wx::bench::ModelWeightsView<128> w128{wx::bench_weights::mlp128::kW1, wx::bench_weights::mlp128::kB1,
                                                wx::bench_weights::mlp128::kW2, wx::bench_weights::mlp128::kB2,
                                                wx::bench_weights::mlp128::kW3, wx::bench_weights::mlp128::kB3};
    const wx::bench::ModelWeightsView<512> w512{wx::bench_weights::mlp512::kW1, wx::bench_weights::mlp512::kB1,
                                                wx::bench_weights::mlp512::kW2, wx::bench_weights::mlp512::kB2,
                                                wx::bench_weights::mlp512::kW3, wx::bench_weights::mlp512::kB3};

    run_size(w32, rows, csv, commit, 2000, 10000);
    std::cout << "\n";
    run_size(w128, rows, csv, commit, 500, 5000);
    std::cout << "\n";
    run_size(w512, rows, csv, commit, 100, 1000);

    // Chart C: Interface cost on host (virtual vs CRTP vs concept) at H=32.
    std::cout << "\n=== Host Interface Cost (H=32) ===\n";
    const wx::bench::VirtualMlp32 v_mlp{};
    const wx::bench::VirtualForecaster* volatile v_ptr = &v_mlp;  // prevents devirtualization
    const wx::bench::CrtpMlp32 crtp_mlp{};
    const wx::Mlp32 concept_mlp = wx::make_mlp32();

    auto call_concept = [](const wx::bench::FeatureForecaster auto& m, const wx::FeatureVec& f) noexcept {
        return m.forward_features(f);
    };

    write_row(csv, commit, "interface", "virtual_base", "language", 32,
              benchmark_ns([&](const wx::FeatureVec& f) { return v_ptr->forward_features(f); }, rows, 100, 10000), "");
    write_row(csv, commit, "interface", "crtp", "language", 32,
              benchmark_ns([&](const wx::FeatureVec& f) { return crtp_mlp.forward_features(f); }, rows, 100, 10000), "");
    write_row(csv, commit, "interface", "concept", "language", 32,
              benchmark_ns([&](const wx::FeatureVec& f) { return call_concept(concept_mlp, f); }, rows, 100, 10000), "");

    std::cout << "\nWrote " << out_csv << "\n";
    return 0;
}
