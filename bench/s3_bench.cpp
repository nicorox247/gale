// ESP32-S3 on-chip benchmark harness for Charts B (Optimization Ladder + Size
// Sweep) and C (Interface Cost: virtual vs. CRTP vs. concept).
//
// Built ONLY via `pio run -e esp32s3-bench -t upload` (NEVER published by CI).
// Protocol:
//   - CPU fixed at 240 MHz, Wi-Fi off
//   - Golden inputs read through a volatile index (prevents constant folding)
//   - esp_cpu_get_cycle_count(): 100 warm-up runs, 10,000 timed runs -> median & p99
//   - Prints CSV rows matching results/results.csv + heap/stack high-water marks.
#include <Arduino.h>
#include <WiFi.h>
#include <esp_cpu.h>
#include <esp_task_wdt.h>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#include <wx/features.hpp>
#include <wx/mlp.hpp>
#include <wx/weights.hpp>

#include "interfaces.hpp"
#include "ladder.hpp"
#if __has_include("weights_sweep.hpp")
#include "weights_sweep.hpp"
#define WX_HAS_SWEEP 1
#else
#define WX_HAS_SWEEP 0
#endif

namespace {

// 4 representative runtime feature rows (read via volatile index so the
// compiler cannot fold constexpr weights with constant inputs).
constexpr std::array<wx::FeatureVec, 4> kRuntimeInputs{{
    {1013.2f, -1.8f, -3.1f, 14.5f, 78.0f, 3.8f, -1.2f, 6.0f, 0.5f, 0.866f, 0.2f, 0.98f},
    {1024.6f, 2.1f, 4.0f, 22.1f, 42.0f, 13.4f, 3.5f, -8.0f, -0.5f, 0.866f, 0.9f, -0.43f},
    {998.4f, -4.2f, -7.8f, 6.2f, 92.0f, 1.2f, -2.0f, 11.0f, -0.866f, -0.5f, -0.7f, 0.71f},
    {1016.0f, 0.2f, -0.4f, 18.0f, 60.0f, 7.8f, 0.4f, -1.0f, 0.866f, -0.5f, -0.1f, -0.99f},
}};

volatile float g_sink = 0.0f;

// Step 6: Hot forward function placed in Instruction RAM (IRAM_ATTR) with
// weights copied into internal SRAM.
template <std::size_t H>
IRAM_ATTR wx::Forecast step6_iram_forward(const wx::MlpForecaster<H, H>& model,
                                          const wx::FeatureVec& raw) noexcept {
    return model.forward_features(raw);
}

struct CycleStats {
    std::uint32_t median_cycles{};
    std::uint32_t p99_cycles{};
    std::size_t heap_before{};
    std::size_t heap_after{};
};

template <class Fn>
CycleStats measure_cycles(Fn&& fn, int warmup, int runs) {
    const std::size_t heap_before = ESP.getFreeHeap();
    for (int i = 0; i < warmup; ++i) {
        const volatile std::size_t idx = static_cast<std::size_t>(i) % kRuntimeInputs.size();
        const auto out = fn(kRuntimeInputs[idx]);
        g_sink = out.rain_prob + out.temp_6h.value + out.pressure_6h.value;
    }

    std::vector<std::uint32_t> samples(static_cast<std::size_t>(runs));
    for (int i = 0; i < runs; ++i) {
        const volatile std::size_t idx = static_cast<std::size_t>(i) % kRuntimeInputs.size();
        const auto& feat = kRuntimeInputs[idx];
        const std::uint32_t c0 = esp_cpu_get_cycle_count();
        const auto out = fn(feat);
        const std::uint32_t c1 = esp_cpu_get_cycle_count();
        g_sink = out.rain_prob + out.temp_6h.value + out.pressure_6h.value;
        samples[static_cast<std::size_t>(i)] = c1 - c0;
    }
    const std::size_t heap_after = ESP.getFreeHeap();

    std::sort(samples.begin(), samples.end());
    return {
        .median_cycles = samples[samples.size() / 2],
        .p99_cycles = samples[(samples.size() * 99) / 100],
        .heap_before = heap_before,
        .heap_after = heap_after,
    };
}

void print_csv(const char* chart, const char* step, const char* kind, int hidden, const CycleStats& st,
               const char* notes) {
    // At 240 MHz: 1 cycle = 1000 / 240 ns = 4.16667 ns.
    const double med_ns = static_cast<double>(st.median_cycles) * (1000.0 / 240.0);
    const double p99_ns = static_cast<double>(st.p99_cycles) * (1000.0 / 240.0);
    Serial.printf("s3,esp32s3,%s,%s,%s,%d,pio_default,%.1f,%.1f,cycles_med=%lu;cycles_p99=%lu;heap=%u->%u;%s\n", chart,
                  step, kind, hidden, med_ns, p99_ns, static_cast<unsigned long>(st.median_cycles),
                  static_cast<unsigned long>(st.p99_cycles), static_cast<unsigned>(st.heap_before),
                  static_cast<unsigned>(st.heap_after), notes);
}

template <std::size_t H>
void run_ladder_size(wx::bench::ModelWeightsView<H> w, int runs_slow, int runs_fast) {
    const int h = static_cast<int>(H);
    const wx::bench::Step1VecDouble<H> s1{w};
    const wx::bench::Step2VecFloat<H> s2{w};
    const wx::bench::Step3ContiguousFloat<H> s3{w};
    const auto s4 = wx::bench::make_step4(w);

    print_csv("ladder", "step1_vec_double", "baseline", h,
              measure_cycles([&](const wx::FeatureVec& f) { return s1.forward_features(f); }, 10, runs_slow), "");
    print_csv("ladder", "step2_vec_float", "platform", h,
              measure_cycles([&](const wx::FeatureVec& f) { return s2.forward_features(f); }, 10, runs_slow), "");
    print_csv("ladder", "step3_contiguous_float", "language", h,
              measure_cycles([&](const wx::FeatureVec& f) { return s3.forward_features(f); }, 100, runs_fast), "");
    print_csv("ladder", "step4_dense_constexpr", "language", h,
              measure_cycles([&](const wx::FeatureVec& f) { return s4.forward_features(f); }, 100, runs_fast), "");
    print_csv("ladder", "step5_raw_c_loops", "language", h,
              measure_cycles(
                  [&](const wx::FeatureVec& f) {
                      return wx::bench::step5_raw_c_forward<H>(f.data(), wx::weights::kFeatureMean.data(),
                                                               wx::weights::kFeatureInvStd.data(), w.w1.data(),
                                                               w.b1.data(), w.w2.data(), w.b2.data(), w.w3.data(),
                                                               w.b3.data());
                  },
                  100, runs_fast),
              "zero-overhead check");

    // Step 6: IRAM_ATTR hot function + weights in internal SRAM (when small enough to fit).
    if constexpr (H <= 128) {
        static std::array<float, H * wx::kNumFeatures> ram_w1;
        static std::array<float, H> ram_b1;
        static std::array<float, H * H> ram_w2;
        static std::array<float, H> ram_b2;
        static std::array<float, 3 * H> ram_w3;
        static std::array<float, 3> ram_b3;
        std::copy(w.w1.begin(), w.w1.end(), ram_w1.begin());
        std::copy(w.b1.begin(), w.b1.end(), ram_b1.begin());
        std::copy(w.w2.begin(), w.w2.end(), ram_w2.begin());
        std::copy(w.b2.begin(), w.b2.end(), ram_b2.begin());
        std::copy(w.w3.begin(), w.w3.end(), ram_w3.begin());
        std::copy(w.b3.begin(), w.b3.end(), ram_b3.begin());
        const wx::MlpForecaster<H, H> s6{wx::weights::kFeatureMean, wx::weights::kFeatureInvStd,
                                         {ram_w1, ram_b1}, {ram_w2, ram_b2}, {ram_w3, ram_b3}};
        print_csv("ladder", "step6_iram_sram", "platform", h,
                  measure_cycles([&](const wx::FeatureVec& f) { return step6_iram_forward(s6, f); }, 100, runs_fast),
                  "IRAM_ATTR + SRAM weights");
    }

    // Step 7: int8 weights via the exact same Dense<In, Out, std::int8_t> template.
    const auto s7_owner = std::make_unique<wx::bench::Step7Int8Model<H>>(w);
    const auto s7 = s7_owner->view();
    print_csv("ladder", "step7_int8_dense", "platform", h,
              measure_cycles([&](const wx::FeatureVec& f) { return s7.forward_features(f); }, 100, runs_fast),
              "int8 weights");
}

}  // namespace

void setup() {
    Serial.begin(115200);
    delay(1500);

    WiFi.mode(WIFI_OFF);
    setCpuFrequencyMhz(240);
    esp_task_wdt_deinit();

    Serial.println("# === ESP32-S3 Bench (240 MHz, Wi-Fi OFF) ===");
    Serial.printf("# free_heap=%lu psram=%lu stack_hwm=%u\n", static_cast<unsigned long>(ESP.getFreeHeap()),
                  static_cast<unsigned long>(ESP.getPsramSize()),
                  static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)));
    Serial.println("commit,platform,chart,step,kind,hidden,opt_level,median_ns,p99_ns,notes");

    const wx::bench::ModelWeightsView<32> w32{wx::weights::mlp32::kW1, wx::weights::mlp32::kB1,
                                              wx::weights::mlp32::kW2, wx::weights::mlp32::kB2,
                                              wx::weights::mlp32::kW3, wx::weights::mlp32::kB3};
    run_ladder_size(w32, 200, 10000);

#if WX_HAS_SWEEP
    const wx::bench::ModelWeightsView<128> w128{wx::bench_weights::mlp128::kW1, wx::bench_weights::mlp128::kB1,
                                                wx::bench_weights::mlp128::kW2, wx::bench_weights::mlp128::kB2,
                                                wx::bench_weights::mlp128::kW3, wx::bench_weights::mlp128::kB3};
    run_ladder_size(w128, 50, 2000);

    const wx::bench::ModelWeightsView<512> w512{wx::bench_weights::mlp512::kW1, wx::bench_weights::mlp512::kB1,
                                                wx::bench_weights::mlp512::kW2, wx::bench_weights::mlp512::kB2,
                                                wx::bench_weights::mlp512::kW3, wx::bench_weights::mlp512::kB3};
    run_ladder_size(w512, 5, 200);
#endif

    // Chart C: Interface cost on ESP32-S3 (H=32)
    const wx::bench::VirtualMlp32 v_mlp{};
    const wx::bench::VirtualForecaster* volatile v_ptr = &v_mlp;
    const wx::bench::CrtpMlp32 crtp_mlp{};
    const wx::Mlp32 concept_mlp = wx::make_mlp32();
    auto call_concept = [](const wx::bench::FeatureForecaster auto& m, const wx::FeatureVec& f) noexcept {
        return m.forward_features(f);
    };

    print_csv("interface", "virtual_base", "language", 32,
              measure_cycles([&](const wx::FeatureVec& f) { return v_ptr->forward_features(f); }, 100, 10000), "");
    print_csv("interface", "crtp", "language", 32,
              measure_cycles([&](const wx::FeatureVec& f) { return crtp_mlp.forward_features(f); }, 100, 10000), "");
    print_csv("interface", "concept", "language", 32,
              measure_cycles([&](const wx::FeatureVec& f) { return call_concept(concept_mlp, f); }, 100, 10000), "");

    Serial.printf("# DONE stack_hwm=%u free_heap=%lu\n",
                  static_cast<unsigned>(uxTaskGetStackHighWaterMark(nullptr)),
                  static_cast<unsigned long>(ESP.getFreeHeap()));
}

void loop() { delay(10000); }
