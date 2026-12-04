// Host tests for lib/core. Three kinds:
//   1. static_assert: checked by the compiler; a failure stops the build.
//   2. Negative tests: things that must NOT compile, checked through concepts.
//   3. doctest cases: run on the laptop with `pio test -e native`.
#define DOCTEST_CONFIG_IMPLEMENT
#include <doctest.h>

#include <array>
#include <concepts>
#include <string_view>

#include <wx/command.hpp>
#include <wx/fixed_text.hpp>
#include <wx/reading.hpp>
#include <wx/ring_buffer.hpp>
#include <wx/telemetry.hpp>
#include <wx/units.hpp>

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
                   R"("temp_c":21.50,"rh_pct":45.25,"p_hpa":1013.2500,"gas_kohm":120.50})");
}

TEST_CASE("telemetry formats a failed read") {
    const Packet p{.firmware = "dev", .seq = 8, .unix_s = 0, .uptime_ms = 1, .result = std::unexpected(SensorError::ReadFailed)};
    std::array<char, 384> buf{};
    const auto json = to_json(p, "node", buf);
    REQUIRE(json.has_value());
    CHECK(*json == R"({"device":"node","fw":"dev","seq":8,"t":0,"uptime_ms":1,"ok":false,"error":"read_failed"})");
}

TEST_CASE("telemetry refuses to truncate") {
    const Packet p{.seq = 1, .unix_s = 0, .uptime_ms = 0, .result = std::unexpected(SensorError::NotFound)};
    std::array<char, 16> tiny{};
    CHECK_FALSE(to_json(p, "node", tiny).has_value());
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
