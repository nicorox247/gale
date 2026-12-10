// 2025 Central Park backtest in C++ using the exact lib/core code the board runs.
//
// Evaluates Persistence, Zambretti (rain only, D-008), Linear, and MLP-32 on
// all 8,409 aligned hours of 2025, compares serial vs. std::jthread parallel
// execution, and writes Chart A metrics to results/backtest_2025.csv.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include <wx/forecaster.hpp>
#include <wx/mlp.hpp>
#include <wx/persistence.hpp>

namespace {

struct Row {
    wx::ForecastInput in;
    bool true_rain{};
    float true_temp_c{};
    float true_pres_hpa{};
};

struct Metrics {
    std::string name;
    bool rain_only = false;
    double brier = 0.0;
    double rain_skill = 0.0;
    std::size_t hits = 0;
    std::size_t misses = 0;
    std::size_t false_alarms = 0;
    double temp_mae_f = 0.0;
    double temp_skill = 0.0;
    double pres_mae_hpa = 0.0;
    double pres_skill = 0.0;
};

std::vector<Row> load_csv(const std::string& path) {
    std::ifstream f(path);
    if (!f) {
        std::cerr << "ERROR: cannot open " << path << "\n";
        std::exit(1);
    }
    std::string line;
    std::getline(f, line);  // header

    std::vector<Row> rows;
    rows.reserve(9000);
    while (std::getline(f, line)) {
        if (line.empty()) continue;
        std::vector<std::string> c;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, ',')) c.push_back(item);
        if (c.size() < 11) continue;

        rows.push_back(Row{
            .in =
                wx::ForecastInput{
                    .pressure_now = wx::Pressure{std::stof(c[1])},
                    .pressure_3h = wx::Pressure{std::stof(c[2])},
                    .pressure_6h = wx::Pressure{std::stof(c[3])},
                    .temp_now = wx::Temperature{std::stof(c[4])},
                    .temp_3h = wx::Temperature{std::stof(c[5])},
                    .humidity_now = wx::RelHumidity{std::stof(c[6])},
                    .humidity_3h = wx::RelHumidity{std::stof(c[7])},
                    .unix_s = std::stoll(c[0]),
                },
            .true_rain = (std::stoi(c[8]) != 0),
            .true_temp_c = std::stof(c[9]),
            .true_pres_hpa = std::stof(c[10]),
        });
    }
    return rows;
}

template <wx::Forecaster F>
Metrics evaluate(const std::string& name, const F& model, const std::vector<Row>& rows,
                 const Metrics* baseline = nullptr, bool rain_only = false) {
    Metrics m{.name = name, .rain_only = rain_only};
    double brier_sum = 0.0;
    double temp_err_sum = 0.0;
    double pres_err_sum = 0.0;

    for (const Row& r : rows) {
        const wx::Forecast pred = model.predict(r.in);
        const double p_rain = std::clamp(static_cast<double>(pred.rain_prob), 0.0, 1.0);
        const double y_rain = r.true_rain ? 1.0 : 0.0;
        const double diff = p_rain - y_rain;
        brier_sum += diff * diff;

        const bool pred_rain = p_rain >= 0.5;
        if (pred_rain && r.true_rain) ++m.hits;
        else if (!pred_rain && r.true_rain) ++m.misses;
        else if (pred_rain && !r.true_rain) ++m.false_alarms;

        if (!rain_only) {
            temp_err_sum += std::fabs(static_cast<double>(pred.temp_6h.value) - static_cast<double>(r.true_temp_c));
            pres_err_sum += std::fabs(static_cast<double>(pred.pressure_6h.value) - static_cast<double>(r.true_pres_hpa));
        }
    }

    const auto n = static_cast<double>(rows.size());
    m.brier = brier_sum / n;
    if (!rain_only) {
        m.temp_mae_f = (temp_err_sum / n) * 1.8;
        m.pres_mae_hpa = pres_err_sum / n;
    }
    if (baseline != nullptr) {
        m.rain_skill = 1.0 - (m.brier / baseline->brier);
        if (!rain_only) {
            m.temp_skill = 1.0 - (m.temp_mae_f / baseline->temp_mae_f);
            m.pres_skill = 1.0 - (m.pres_mae_hpa / baseline->pres_mae_hpa);
        }
    }
    return m;
}

template <wx::Forecaster F>
double time_serial_ms(const F& model, const std::vector<Row>& rows, int reps, double& checksum_out) {
    using clock = std::chrono::steady_clock;
    double acc = 0.0;
    const auto t0 = clock::now();
    for (int rep = 0; rep < reps; ++rep) {
        for (const Row& r : rows) {
            const auto f = model.predict(r.in);
            acc += static_cast<double>(f.rain_prob + f.temp_6h.value + f.pressure_6h.value);
        }
    }
    const auto t1 = clock::now();
    checksum_out = acc;
    return std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(reps);
}

template <wx::Forecaster F>
double time_parallel_ms(const F& model, const std::vector<Row>& rows, int reps, unsigned n_threads,
                        double& checksum_out) {
    using clock = std::chrono::steady_clock;
    const std::size_t n = rows.size();
    std::vector<double> partial(n_threads, 0.0);

    const auto t0 = clock::now();
    for (int rep = 0; rep < reps; ++rep) {
        std::vector<std::jthread> workers;
        workers.reserve(n_threads);
        for (unsigned tid = 0; tid < n_threads; ++tid) {
            const std::size_t begin = (n * tid) / n_threads;
            const std::size_t end = (n * (tid + 1)) / n_threads;
            workers.emplace_back([&, tid, begin, end]() {
                double local = 0.0;
                for (std::size_t i = begin; i < end; ++i) {
                    const auto f = model.predict(rows[i].in);
                    local += static_cast<double>(f.rain_prob + f.temp_6h.value + f.pressure_6h.value);
                }
                partial[tid] += local;
            });
        }
    }
    const auto t1 = clock::now();

    double acc = 0.0;
    for (double v : partial) acc += v;
    checksum_out = acc;
    return std::chrono::duration<double, std::milli>(t1 - t0).count() / static_cast<double>(reps);
}

}  // namespace

int main(int argc, char** argv) {
    const std::string csv_path = (argc > 1) ? argv[1] : "data/knyc_2025.csv";
    const std::string out_csv = (argc > 2) ? argv[2] : "results/backtest_2025.csv";
    const std::string commit = (argc > 3) ? argv[3] : "dev";

    const auto rows = load_csv(csv_path);
    std::size_t rain_windows = 0;
    for (const auto& r : rows) {
        if (r.true_rain) ++rain_windows;
    }

    const wx::PersistenceForecaster pers{};
    const wx::ZambrettiForecaster zamb{};
    const auto lin = wx::make_linear();
    const auto mlp = wx::make_mlp32();

    const Metrics m_pers = evaluate("persistence", pers, rows, nullptr, false);
    const Metrics m_zamb = evaluate("zambretti", zamb, rows, &m_pers, true);
    const Metrics m_lin = evaluate("linear", lin, rows, &m_pers, false);
    const Metrics m_mlp = evaluate("mlp_32", mlp, rows, &m_pers, false);

    const std::vector<Metrics> all{m_pers, m_zamb, m_lin, m_mlp};

    std::cout << "=== C++ 2025 Backtest (lib/core, commit=" << commit << ") ===\n";
    std::cout << "Rows: " << rows.size() << " | Rain windows (>= 0.01 in / 6h): " << rain_windows
              << " (" << std::fixed << std::setprecision(1)
              << (100.0 * static_cast<double>(rain_windows) / static_cast<double>(rows.size())) << "%)\n\n";

    std::cout << std::left << std::setw(13) << "Model"
              << "| " << std::right << std::setw(7) << "Brier" << " " << std::setw(8) << "R-Skill"
              << " | " << std::setw(4) << "Hit" << " " << std::setw(4) << "Miss" << " " << std::setw(4) << "FA"
              << " | " << std::setw(8) << "T-MAE(F)" << " " << std::setw(8) << "T-Skill"
              << " | " << std::setw(7) << "P-MAE" << " " << std::setw(8) << "P-Skill" << "\n";
    std::cout << std::string(94, '-') << "\n";

    for (const auto& m : all) {
        std::cout << std::left << std::setw(13) << m.name << "| "
                  << std::right << std::fixed << std::setprecision(4) << std::setw(7) << m.brier << " "
                  << std::showpos << std::setprecision(3) << std::setw(8) << m.rain_skill << std::noshowpos << " | "
                  << std::setw(4) << m.hits << " " << std::setw(4) << m.misses << " " << std::setw(4) << m.false_alarms
                  << " | ";
        if (m.rain_only) {
            std::cout << std::setw(8) << "n/a" << " " << std::setw(8) << "n/a"
                      << " | " << std::setw(7) << "n/a" << " " << std::setw(8) << "n/a" << "\n";
        } else {
            std::cout << std::setprecision(2) << std::setw(8) << m.temp_mae_f << " "
                      << std::showpos << std::setprecision(3) << std::setw(8) << m.temp_skill << std::noshowpos
                      << " | " << std::setprecision(2) << std::setw(7) << m.pres_mae_hpa << " "
                      << std::showpos << std::setprecision(3) << std::setw(8) << m.pres_skill << std::noshowpos << "\n";
        }
    }

    // Serial vs. parallel (std::jthread) timing on the full 2025 set (50 passes).
    constexpr int kReps = 50;
    const unsigned n_threads = std::max(1u, std::thread::hardware_concurrency());
    double chk_serial = 0.0;
    double chk_par = 0.0;
    const double ms_serial = time_serial_ms(mlp, rows, kReps, chk_serial);
    const double ms_par = time_parallel_ms(mlp, rows, kReps, n_threads, chk_par);

    std::cout << "\nBacktest throughput (MLP-32 x " << rows.size() << " rows, avg of " << kReps << " passes):\n"
              << std::fixed << std::setprecision(3)
              << "  Serial (1 thread)             : " << ms_serial << " ms\n"
              << "  Parallel (std::jthread x " << n_threads << ") : " << ms_par << " ms"
              << "  (" << std::setprecision(2) << (ms_serial / ms_par) << "x speedup)\n"
              << "  Checksum diff                 : " << std::scientific << std::fabs(chk_serial - chk_par) << "\n";

    std::ofstream out(out_csv);
    if (!out) {
        std::cerr << "ERROR: cannot write " << out_csv << "\n";
        return 1;
    }
    out << "commit,model,rows,rain_windows,brier,rain_skill,hits,misses,false_alarms,"
           "temp_mae_f,temp_skill,pres_mae_hpa,pres_skill,serial_ms,parallel_ms,threads\n";
    for (const auto& m : all) {
        out << commit << "," << m.name << "," << rows.size() << "," << rain_windows << ","
            << std::fixed << std::setprecision(6) << m.brier << "," << m.rain_skill << ","
            << m.hits << "," << m.misses << "," << m.false_alarms << ",";
        if (m.rain_only) {
            out << ",,,,";
        } else {
            out << m.temp_mae_f << "," << m.temp_skill << "," << m.pres_mae_hpa << "," << m.pres_skill << ",";
        }
        out << ms_serial << "," << ms_par << "," << n_threads << "\n";
    }
    std::cout << "\nWrote " << out_csv << "\n";
    return 0;
}
