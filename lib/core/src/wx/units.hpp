// Physical quantities as types.
//
// A Point is an absolute reading (1013.2 hPa, 21.5 degC). A Delta is the
// difference between two readings (-1.4 hPa over three hours). The split is
// the one std::chrono makes between time_point and duration:
//
//     Point - Point -> Delta        Point + Delta -> Point
//     Delta + Delta -> Delta        k * Delta     -> Delta
//     Point + Point -> does not compile
//
// Each wrapper holds a single float, so it costs nothing at runtime.
#pragma once

#include <compare>

namespace wx {

template <class Dim>
struct Delta {
    float value{};

    constexpr Delta operator-() const noexcept { return Delta{-value}; }
    friend constexpr Delta operator+(Delta a, Delta b) noexcept { return Delta{a.value + b.value}; }
    friend constexpr Delta operator-(Delta a, Delta b) noexcept { return Delta{a.value - b.value}; }
    friend constexpr Delta operator*(float k, Delta d) noexcept { return Delta{k * d.value}; }
    constexpr auto operator<=>(const Delta&) const = default;
};

template <class Dim>
struct Point {
    float value{};

    friend constexpr Delta<Dim> operator-(Point a, Point b) noexcept { return Delta<Dim>{a.value - b.value}; }
    friend constexpr Point operator+(Point p, Delta<Dim> d) noexcept { return Point{p.value + d.value}; }
    friend constexpr Point operator-(Point p, Delta<Dim> d) noexcept { return Point{p.value - d.value}; }
    constexpr auto operator<=>(const Point&) const = default;
};

namespace dim {
struct Pressure;       // hPa
struct Temperature;    // degrees Celsius
struct RelHumidity;    // percent
struct GasResistance;  // kilo-ohms
struct Altitude;       // metres above mean sea level
}  // namespace dim

using Pressure = Point<dim::Pressure>;
using PressureDelta = Delta<dim::Pressure>;
using Temperature = Point<dim::Temperature>;
using TemperatureDelta = Delta<dim::Temperature>;
using RelHumidity = Point<dim::RelHumidity>;
using GasResistance = Point<dim::GasResistance>;
using Altitude = Point<dim::Altitude>;

// Literals. Absolute values are range-checked at compile time: an
// out-of-range literal calls a function that is not constexpr, which a
// consteval function cannot do, so the build fails and names the problem.
namespace literals {

void pressure_outside_physical_range();     // deliberately never defined
void temperature_outside_physical_range();  // deliberately never defined
void altitude_outside_physical_range();     // deliberately never defined

consteval Pressure operator""_hPa(long double v) {
    if (v < 300.0L || v > 1100.0L) pressure_outside_physical_range();
    return Pressure{static_cast<float>(v)};
}
consteval Pressure operator""_hPa(unsigned long long v) {
    if (v < 300 || v > 1100) pressure_outside_physical_range();
    return Pressure{static_cast<float>(v)};
}
consteval PressureDelta operator""_dhPa(long double v) { return PressureDelta{static_cast<float>(v)}; }

consteval Temperature operator""_degC(long double v) {
    if (v < -90.0L || v > 60.0L) temperature_outside_physical_range();
    return Temperature{static_cast<float>(v)};
}
consteval TemperatureDelta operator""_ddegC(long double v) { return TemperatureDelta{static_cast<float>(v)}; }

// Metres above sea level: from the Dead Sea shore to a high mountain station.
consteval Altitude operator""_m(long double v) {
    if (v < -430.0L || v > 5000.0L) altitude_outside_physical_range();
    return Altitude{static_cast<float>(v)};
}

}  // namespace literals
}  // namespace wx
