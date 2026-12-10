// Host tests for lib/core. Three kinds:
//   1. static_assert: checked by the compiler; a failure stops the build.
//   2. Negative tests: things that must NOT compile, checked through concepts.
//   3. doctest cases: run on the laptop with `pio test -e native`.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <array>
#include <cmath>
#include <concepts>
#include <fstream>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

#include <wx/backfill.hpp>
#include <wx/command.hpp>
#include <wx/dense.hpp>
#include <wx/features.hpp>
#include <wx/fixed_text.hpp>
#include <wx/forecaster.hpp>
#include <wx/mlp.hpp>
#include <wx/nn_forecast.hpp>
#include <wx/persistence.hpp>
#include <wx/reading.hpp>
#include <wx/ring_buffer.hpp>
#include <wx/telemetry.hpp>
#include <wx/units.hpp>
#include <wx/zambretti.hpp>

using namespace wx;
using namespace wx::literals;

// ---------------------------------------------------------------- 1 and 2: units
template <class A, class B>
concept Addable = requires(A a, B b) { a + b; };
template <class A, class B>
concept Subtractable = requires(A a, B b) { a - b; };

static_assert(!Addable<Temperature, Temperature>, "adding two absolute temperatures is meaningless");
static_assert(!Addable<Pressure, Pressure>);
static_assert(!Addable<Pressure, TemperatureDelta>, "units never mix");
static_assert(!Subtractable<Pressure, Temperature>);
static_assert(!std::convertible_to<float, Pressure>, "a bare float is not a pressure");
static_assert(std::same_as<decltype(Pressure{} - Pressure{}), PressureDelta>);
static_assert(std::same_as<decltype(Pressure{} + PressureDelta{}), Pressure>);
static_assert(sizeof(Pressure) == sizeof(float), "zero space overhead");

static_assert((1013.25_hPa - 1010.0_hPa) == 3.25_dhPa);
static_assert(-1.5_dhPa < 0.0_dhPa);
// Each of these lines must fail to compile if uncommented:
//   constexpr auto a = 5000.0_hPa;        // outside 300..1100 hPa
//   constexpr auto b = -1013.0_hPa;       // no unary minus on an absolute value
//   constexpr auto c = 20.0_degC + 1.0_degC;

// ---------------------------------------------------------------- 1: ring buffer at compile time
// Undefined behaviour is not allowed during constant evaluation, so an
// out-of-bounds read in this path would be a compile error.
constexpr bool ring_buffer_wraps_and_keeps_gaps() {
    StaticRingBuffer<int, 3> b;
    b.push(1);
    b.push(std::nullopt);
    b.push(3);
    b.push(4);  // overwrites 1
    return b.size() == 3 && b.back(0) == 4 && b.back(1) == 3 && !b.back(2).has_value() && !b.back(3).has_value();
}
static_assert(ring_buffer_wraps_and_keeps_gaps());

// ---------------------------------------------------------------- 1: fixed text
constexpr bool fixed_text_refuses_instead_of_truncating() {
    FixedText<4> t;
    const bool fits = t.assign("abcd");
    const bool too_long = t.assign("abcde");  // refused: contents unchanged
    return fits && !too_long && t.view() == "abcd" && t.c_str()[4] == '\0';
}
static_assert(fixed_text_refuses_instead_of_truncating());
static_assert(FixedText<63>::buffer_size() == 64, "room for the terminator");

// ---------------------------------------------------------------- 1: command parsing
static_assert(parse_command("r").kind == CommandKind::ReadNow);
static_assert(parse_command("  r \r\n").kind == CommandKind::ReadNow, "line endings and padding ignored");
static_assert(parse_command("").kind == CommandKind::Empty);
static_assert(parse_command("\r\n").kind == CommandKind::Empty);
static_assert(parse_command("r now").kind == CommandKind::Invalid, "commands without arguments reject them");
static_assert(parse_command("rm").kind == CommandKind::Invalid);
static_assert(parse_command("set colour blue").kind == CommandKind::Invalid, "unknown setting");
static_assert(parse_command("set").kind == CommandKind::Invalid);

constexpr bool set_keeps_inner_spaces() {
    const Command c = parse_command("set ssid  My Home Wifi  ");
    return c.kind == CommandKind::Set && c.key == SettingKey::WifiSsid && c.value == "My Home Wifi";
}
static_assert(set_keeps_inner_spaces(), "SSIDs may contain spaces");

constexpr bool set_without_value_clears() {
    const Command c = parse_command("set token");
    return c.kind == CommandKind::Set && c.key == SettingKey::GithubToken && c.value.empty();
}
static_assert(set_without_value_clears());

constexpr bool every_key_round_trips() {
    for (const SettingKey k : kAllSettingKeys)
        if (setting_key_from(to_string(k)) != k || to_string(k).size() > 15) return false;  // 15 = NVS key limit
    return true;
}
static_assert(every_key_round_trips());
static_assert(!is_secret(SettingKey::WifiSsid) && is_secret(SettingKey::WifiPassword) &&
              is_secret(SettingKey::UploadUrl) && is_secret(SettingKey::GithubToken));

// ---------------------------------------------------------------- 1: Zambretti
using std::chrono::December;
using std::chrono::July;
static_assert(classify_trend(2.0_dhPa) == PressureTrend::Rising);
static_assert(classify_trend(-2.0_dhPa) == PressureTrend::Falling);
static_assert(classify_trend(1.6_dhPa) == PressureTrend::Steady, "the threshold itself is still steady");
static_assert(classify_trend(-1.0_dhPa) == PressureTrend::Steady);

// Spot checks against the published tables (winter unless noted).
static_assert(zambretti(1013.0_hPa, PressureTrend::Steady, December).letter == 'E');
static_assert(zambretti(1013.0_hPa, PressureTrend::Steady, December).text == "Fine, possible showers");
static_assert(zambretti(1013.0_hPa, PressureTrend::Rising, December).letter == 'C');
static_assert(zambretti(1013.0_hPa, PressureTrend::Falling, December).letter == 'O');
static_assert(zambretti(1013.0_hPa, PressureTrend::Falling, July).letter == 'R', "summer shifts a falling glass down");
static_assert(zambretti(1045.0_hPa, PressureTrend::Steady, December).letter == 'A');
static_assert(zambretti(955.0_hPa, PressureTrend::Falling, December).letter == 'Z');
static_assert(!zambretti(1050.0_hPa, PressureTrend::Steady, December).exceptional, "top of the scale is ordinary");
static_assert(zambretti(1060.0_hPa, PressureTrend::Steady, December).exceptional);
static_assert(zambretti(940.0_hPa, PressureTrend::Falling, December).exceptional);

constexpr bool every_forecast_is_a_letter() {
    for (int p = 900; p <= 1100; ++p)
        for (const auto t : {PressureTrend::Falling, PressureTrend::Steady, PressureTrend::Rising})
            for (const auto m : {December, July}) {
                const auto z = zambretti(Pressure{static_cast<float>(p)}, t, m);
                if (z.letter < 'A' || z.letter > 'Z' || z.text.empty()) return false;
            }
    return true;
}
static_assert(every_forecast_is_a_letter(), "no pressure, trend or season indexes outside the tables");

static_assert(month_from_unix(1'796'415'480) == December, "2026-12-04, from a logged reading");
static_assert(!month_from_unix(0).has_value(), "no month before the clock syncs");

constexpr bool trend_needs_both_ends() {
    StaticRingBuffer<Reading, 4> h;
    h.push(Reading{.pressure = 1010.0_hPa});
    h.push(std::nullopt);
    h.push(Reading{.pressure = 1012.0_hPa});
    return pressure_change(h, 2) == 2.0_dhPa && !pressure_change(h, 1).has_value() &&
           !pressure_change(h, 3).has_value();
}
static_assert(trend_needs_both_ends(), "a gap is missing data, never 'no change'");
// Must not compile if uncommented:
//   constexpr auto bad = 6000.0_m;   // outside -430..5000 m

// ---------------------------------------------------------------- 3: runtime cases
TEST_CASE("ring buffer reports lag in ticks, including failed reads") {
    StaticRingBuffer<int, 181> history;
    for (int i = 0; i < 200; ++i) history.push(i % 10 == 0 ? std::nullopt : std::optional<int>{i});
    CHECK(history.size() == 181);
    CHECK(history.back(0) == 199);
    CHECK_FALSE(history.back(9).has_value());  // tick 190 was a failed read
    CHECK(history.back(180) == 19);
    CHECK_FALSE(history.back(181).has_value());  // beyond what we hold
}

TEST_CASE("plausibility rejects bus garbage") {
    const Reading ok{.temperature = 21.0_degC, .humidity = RelHumidity{40.0f}, .pressure = 1012.0_hPa,
                     .gas = GasResistance{50.0f}};
    CHECK(plausible(ok));
    Reading bad = ok;
    bad.pressure = Pressure{0.0f};
    CHECK_FALSE(plausible(bad));
}

TEST_CASE("telemetry formats a good reading") {
    const Packet p{.firmware = "abc1234", .seq = 7, .unix_s = 1'765'000'000, .uptime_ms = 420'000,
                   .result = Reading{.temperature = 21.5_degC, .humidity = RelHumidity{45.25f},
                                     .pressure = 1013.25_hPa, .gas = GasResistance{120.5f}}};
    std::array<char, 384> buf{};
    const auto json = to_json(p, "node", buf);
    REQUIRE(json.has_value());
    CHECK(*json == R"({"device":"node","fw":"abc1234","seq":7,"t":1765000000,"uptime_ms":420000,"ok":true,)"
                   R"("temp_c":21.50,"rh_pct":45.25,"p_hpa":1013.2500,"gas_kohm":120.50,"zambretti":null,"forecast":null})");
}

TEST_CASE("telemetry formats a failed read") {
    const Packet p{.firmware = "dev", .seq = 8, .unix_s = 0, .uptime_ms = 1, .result = std::unexpected(SensorError::ReadFailed)};
    std::array<char, 384> buf{};
    const auto json = to_json(p, "node", buf);
    REQUIRE(json.has_value());
    CHECK(*json == R"({"device":"node","fw":"dev","seq":8,"t":0,"uptime_ms":1,"ok":false,"error":"read_failed","zambretti":null,"forecast":null})");
}

TEST_CASE("sea-level pressure from station pressure") {
    CHECK(to_sea_level(1000.0_hPa, 0.0_m).value == doctest::Approx(1000.0));
    CHECK(to_sea_level(1000.0_hPa, 100.0_m).value == doctest::Approx(1011.938).epsilon(1e-5));
}

TEST_CASE("telemetry includes Zambretti and MLP forecasts when present") {
    const Packet p{.firmware = "abc1234", .seq = 9, .unix_s = 1'796'415'480, .uptime_ms = 1,
                   .result = Reading{.temperature = 21.5_degC, .humidity = RelHumidity{45.25f},
                                     .pressure = 1013.25_hPa, .gas = GasResistance{120.5f}},
                   .zambretti = zambretti(1013.0_hPa, PressureTrend::Steady, December),
                   .forecast = Forecast{.rain_prob = 0.25f, .temp_6h = 18.5_degC, .pressure_6h = 1011.25_hPa}};
    std::array<char, 512> buf{};
    const auto json = to_json(p, "node", buf);
    REQUIRE(json.has_value());
    CHECK(json->ends_with(R"("gas_kohm":120.50,"zambretti":"E: Fine, possible showers",)"
                          R"("forecast":{"rain_prob":0.250,"temp_6h_c":18.50,"p_6h_hpa":1011.25}})"));
}

TEST_CASE("telemetry refuses to truncate") {
    const Packet p{.seq = 1, .unix_s = 0, .uptime_ms = 0, .result = std::unexpected(SensorError::NotFound)};
    std::array<char, 16> tiny{};
    CHECK_FALSE(to_json(p, "node", tiny).has_value());
}

// ---------------------------------------------------------------- 4: MLP & golden tests
static_assert(Forecaster<Mlp32>);
static_assert(Forecaster<LinearForecaster<>>);
static_assert(Forecaster<PersistenceForecaster>);
static_assert(Forecaster<ZambrettiForecaster>);

constexpr bool dense_and_relu_at_compile_time() {
    static constexpr std::array<float, 6> kW{1.0f, 2.0f, 3.0f, -1.0f, 0.5f, 1.0f};
    static constexpr std::array<float, 2> kB{0.5f, -1.0f};
    constexpr Dense<3, 2> layer{kW, kB};
    constexpr auto y = relu(layer.forward({1.0f, -2.0f, 3.0f}));
    return y[0] == 6.5f && y[1] == 0.0f;
}
static_assert(dense_and_relu_at_compile_time());

TEST_CASE("golden test: raw readings -> features -> MLP and Linear match PyTorch to < 1e-5") {
    std::ifstream in_file("data/golden.csv");
    REQUIRE(in_file.is_open());

    std::string line;
    std::getline(in_file, line);  // header

    const auto mlp = make_mlp32();
    const auto lin = make_linear();
    std::size_t rows = 0;

    while (std::getline(in_file, line)) {
        if (line.empty()) continue;
        std::vector<std::string> cols;
        std::stringstream ss(line);
        std::string item;
        while (std::getline(ss, item, ',')) cols.push_back(item);
        REQUIRE(cols.size() >= 29);

        const ForecastInput input{
            .pressure_now = Pressure{std::stof(cols[1])},
            .pressure_3h = Pressure{std::stof(cols[2])},
            .pressure_6h = Pressure{std::stof(cols[3])},
            .temp_now = Temperature{std::stof(cols[4])},
            .temp_3h = Temperature{std::stof(cols[5])},
            .humidity_now = RelHumidity{std::stof(cols[6])},
            .humidity_3h = RelHumidity{std::stof(cols[7])},
            .unix_s = std::stoll(cols[0]),
        };

        const auto feats = extract_features(input);
        for (std::size_t j = 0; j < kNumFeatures; ++j) {
            CHECK(std::fabs(feats[j] - std::stof(cols[8 + j])) < 1e-5f);
        }

        const Forecast mlp_out = mlp.predict(input);
        CHECK(std::fabs(mlp_out.rain_prob - std::stof(cols[20])) < 1e-5f);
        CHECK(std::fabs(mlp_out.temp_6h.value - std::stof(cols[21])) < 1e-5f);
        CHECK(std::fabs(mlp_out.pressure_6h.value - std::stof(cols[22])) < 1e-5f);

        const Forecast lin_out = lin.predict(input);
        CHECK(std::fabs(lin_out.rain_prob - std::stof(cols[23])) < 1e-5f);
        CHECK(std::fabs(lin_out.temp_6h.value - std::stof(cols[24])) < 1e-5f);
        CHECK(std::fabs(lin_out.pressure_6h.value - std::stof(cols[25])) < 1e-5f);

        ++rows;
    }
    CHECK(rows == 100);
}

// ---------------------------------------------------------------- 5: NN forecaster (ml/)
TEST_CASE("build_features needs 3 h of history, a synced clock, and a Zambretti forecast") {
    StaticRingBuffer<Reading, 181> history;
    for (int i = 0; i < 181; ++i) history.push(Reading{.humidity = RelHumidity{50.0f}, .pressure = 1013.0_hPa});
    const auto z = zambretti(1013.0_hPa, PressureTrend::Steady, December);

    CHECK_FALSE(build_features(history, 0.0_m, std::chrono::seconds{60}, 0, z).has_value());  // clock not synced
    CHECK_FALSE(build_features(history, 0.0_m, std::chrono::seconds{60}, 1'796'415'480, std::nullopt).has_value());

    StaticRingBuffer<Reading, 181> short_history;
    short_history.push(Reading{.humidity = RelHumidity{50.0f}, .pressure = 1013.0_hPa});
    CHECK_FALSE(build_features(short_history, 0.0_m, std::chrono::seconds{60}, 1'796'415'480, z).has_value());

    CHECK(build_features(history, 0.0_m, std::chrono::seconds{60}, 1'796'415'480, z).has_value());
}

TEST_CASE("build_features reports pressure deltas relative to now, and Zambretti's rank") {
    StaticRingBuffer<Reading, 181> history;
    for (int i = 0; i < 181; ++i) {
        const float pressure = 1000.0f + static_cast<float>(i) * 0.1f;  // rising 0.1 hPa/sample
        history.push(Reading{.humidity = RelHumidity{50.0f}, .pressure = Pressure{pressure}});
    }
    const auto z = zambretti(1013.0_hPa, PressureTrend::Rising, December);
    const auto features = build_features(history, 0.0_m, std::chrono::seconds{60}, 1'796'415'480, z);
    REQUIRE(features.has_value());
    // 1 h = 60 samples at a 60 s period, so delta_1h is 60 steps' worth of the 0.1 hPa/sample rise.
    CHECK((*features)[1] == doctest::Approx(6.0).epsilon(1e-4));   // pressure_delta_1h
    CHECK((*features)[2] == doctest::Approx(12.0).epsilon(1e-4));  // pressure_delta_2h
    CHECK((*features)[3] == doctest::Approx(18.0).epsilon(1e-4));  // pressure_delta_3h
    CHECK((*features)[4] == doctest::Approx(static_cast<double>(z.letter - 'A')).epsilon(1e-6));  // zambretti_rank
}

TEST_CASE("nn_forecast returns a valid probability distribution") {
    const std::array<float, nn_weights::kFeatureCount> features{
        1013.0f, 0.0f, 0.0f, 0.0f, 4.0f, 20.0f, 50.0f, 0.0f, 0.0f, 1.0f, 0.0f, 1.0f,
    };
    const auto forecast = nn_forecast(features);

    float sum = 0.0f;
    for (const float p : forecast.class_probabilities) {
        CHECK(p >= 0.0f);
        CHECK(p <= 1.0f);
        sum += p;
    }
    CHECK(sum == doctest::Approx(1.0).epsilon(1e-4));
    for (const float p : forecast.class_probabilities) CHECK(p <= forecast.class_probabilities[forecast.best_class]);
    CHECK(forecast.best_class < nn_weights::kClassCount);
    CHECK_FALSE(to_string(forecast).empty());
}

// ---------------------------------------------------------------- backfill
TEST_CASE("make_backfill_url derives /backfill from receiver /ingest URLs") {
    std::array<char, 256> buf{};

    const auto url = make_backfill_url("https://wx-receiver.onrender.com/ingest", "wx-node-01", 360, 1'796'415'480, 60, buf);
    REQUIRE(url.has_value());
    CHECK(*url == "https://wx-receiver.onrender.com/backfill?device=wx-node-01&minutes=360&now=1796415480&step=60");

    // Non-receiver URLs (e.g. Google Apps Script) are cleanly skipped.
    CHECK_FALSE(make_backfill_url("https://script.google.com/macros/s/abc/exec", "wx-node-01", 360, 1'796'415'480, 60, buf)
                    .has_value());
    // Invalid inputs and too-small buffers are rejected.
    CHECK_FALSE(make_backfill_url("https://example.com/ingest", "wx-node-01", 360, 0, 60, buf).has_value());
    std::array<char, 24> tiny{};
    CHECK_FALSE(make_backfill_url("https://example.com/ingest", "wx-node-01", 360, 1'796'415'480, 60, tiny).has_value());
}

TEST_CASE("parse_backfill_line parses valid rows, gaps, and rejects malformed/implausible input") {
    const auto r = parse_backfill_line("12.34,55.12,1013.2500\r");
    REQUIRE(r.has_value());
    CHECK(r->temperature.value == doctest::Approx(12.34).epsilon(1e-4));
    CHECK(r->humidity.value == doctest::Approx(55.12).epsilon(1e-4));
    CHECK(r->pressure.value == doctest::Approx(1013.25).epsilon(1e-4));

    CHECK_FALSE(parse_backfill_line("-").has_value());
    CHECK_FALSE(parse_backfill_line("  ").has_value());
    CHECK_FALSE(parse_backfill_line("12.34,55.12").has_value());
    CHECK_FALSE(parse_backfill_line("12.34,55.12,1013.25,99").has_value());
    CHECK_FALSE(parse_backfill_line("abc,55.12,1013.25").has_value());
    CHECK_FALSE(parse_backfill_line("12.34,150.0,1013.25").has_value());  // humidity out of plausible range
}

TEST_CASE("backfilling 360 slots enables immediate MLP forecast on tick 0") {
    StaticRingBuffer<Reading, 361> history;
    for (int i = 0; i < 360; ++i) {
        const auto parsed = parse_backfill_line("15.00,60.00,1010.0000");
        REQUIRE(parsed.has_value());
        history.push(parsed);
    }
    // Live tick 0 pushes the 361st slot.
    history.push(Reading{.temperature = 16.0_degC, .humidity = RelHumidity{55.0f}, .pressure = 1012.0_hPa});

    const auto input = make_forecast_input(history, 37.5_m, 180, 360, 1'796'415'480);
    REQUIRE(input.has_value());
    const auto mlp = make_mlp32();
    const Forecast f = mlp.predict(*input);
    CHECK(f.rain_prob >= 0.0f);
    CHECK(f.rain_prob <= 1.0f);
    CHECK(std::isfinite(f.temp_6h.value));
    CHECK(std::isfinite(f.pressure_6h.value));

    history.clear();
    CHECK(history.size() == 0);
}

// ---------------------------------------------------------------- entry point
// PlatformIO's doctest runner builds its report from the per-case blocks that
// doctest prints only with "success" on; without it every run shows SKIPPED.
int main(int argc, char** argv) {
    doctest::Context context;
    context.setOption("success", true);
    context.applyCommandLine(argc, argv);
    return context.run();
}
