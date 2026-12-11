/// @file
/// @brief Physical quantities as types: `Point<Dim>` (an absolute reading)
/// and `Delta<Dim>` (a difference between two readings), plus the strongly
/// typed aliases (`Pressure`, `Temperature`, ...) and range-checked literals
/// built from them.
///
/// A Point is an absolute reading (1013.2 hPa, 21.5 degC). A Delta is the
/// difference between two readings (-1.4 hPa over three hours). The split is
/// the one std::chrono makes between time_point and duration:
///
///     Point - Point -> Delta        Point + Delta -> Point
///     Delta + Delta -> Delta        k * Delta     -> Delta
///     Point + Point -> does not compile
///
/// Each wrapper holds a single float, so it costs nothing at runtime.
#pragma once

#include <compare>

namespace wx {

/// @brief The difference between two `Point<Dim>` readings of the same
/// physical dimension, e.g. a 3-hour pressure change.
/// @tparam Dim One of the tag types in `wx::dim` (never instantiated, used
/// only to keep deltas of different quantities from being mixed up).
template <class Dim>
struct Delta {
    float value{};  ///< The delta's magnitude, in `Dim`'s unit.

    /// @brief Negation.
    constexpr Delta operator-() const noexcept { return Delta{-value}; }
    /// @brief Adds two deltas of the same dimension.
    friend constexpr Delta operator+(Delta a, Delta b) noexcept { return Delta{a.value + b.value}; }
    /// @brief Subtracts two deltas of the same dimension.
    friend constexpr Delta operator-(Delta a, Delta b) noexcept { return Delta{a.value - b.value}; }
    /// @brief Scales a delta by a dimensionless factor.
    friend constexpr Delta operator*(float k, Delta d) noexcept { return Delta{k * d.value}; }
    /// @brief Ordering and equality, by `value`.
    constexpr auto operator<=>(const Delta&) const = default;
};

/// @brief An absolute reading of a physical quantity, e.g. a sea-level
/// pressure or an air temperature.
/// @tparam Dim One of the tag types in `wx::dim`, matching the `Delta<Dim>`
/// produced by subtracting two `Point<Dim>`s.
template <class Dim>
struct Point {
    float value{};  ///< The reading's magnitude, in `Dim`'s unit.

    /// @brief The difference between two readings.
    friend constexpr Delta<Dim> operator-(Point a, Point b) noexcept { return Delta<Dim>{a.value - b.value}; }
    /// @brief A reading shifted forward by a delta.
    friend constexpr Point operator+(Point p, Delta<Dim> d) noexcept { return Point{p.value + d.value}; }
    /// @brief A reading shifted backward by a delta.
    friend constexpr Point operator-(Point p, Delta<Dim> d) noexcept { return Point{p.value - d.value}; }
    /// @brief Ordering and equality, by `value`.
    constexpr auto operator<=>(const Point&) const = default;
};

/// @brief Tag types identifying a physical dimension; never instantiated.
namespace dim {
struct Pressure;       ///< hPa
struct Temperature;    ///< degrees Celsius
struct RelHumidity;    ///< percent
struct GasResistance;  ///< kilo-ohms
struct Altitude;       ///< metres above mean sea level
}  // namespace dim

using Pressure = Point<dim::Pressure>;            ///< An absolute pressure reading, hPa.
using PressureDelta = Delta<dim::Pressure>;        ///< A pressure change, hPa.
using Temperature = Point<dim::Temperature>;       ///< An absolute temperature reading, degC.
using TemperatureDelta = Delta<dim::Temperature>;  ///< A temperature change, degC.
using RelHumidity = Point<dim::RelHumidity>;       ///< Relative humidity, percent.
using GasResistance = Point<dim::GasResistance>;   ///< BME680 gas sensor resistance, k-ohms.
using Altitude = Point<dim::Altitude>;             ///< Elevation above mean sea level, metres.

/// @brief User-defined literals for the unit types above (`1013.2_hPa`,
/// `21.5_degC`, `37.5_m`, ...).
///
/// Absolute values are range-checked at compile time: an out-of-range
/// literal calls a function that is not constexpr, which a consteval
/// function cannot do, so the build fails and names the problem.
namespace literals {

void pressure_outside_physical_range();     ///< Deliberately never defined; see namespace docs.
void temperature_outside_physical_range();  ///< Deliberately never defined; see namespace docs.
void altitude_outside_physical_range();     ///< Deliberately never defined; see namespace docs.

/// @brief A pressure literal, e.g. `1013.2_hPa`. Compile error outside 300-1100 hPa.
consteval Pressure operator""_hPa(long double v) {
    if (v < 300.0L || v > 1100.0L) pressure_outside_physical_range();
    return Pressure{static_cast<float>(v)};
}
/// @brief Integer form of `operator""_hPa`, e.g. `1013_hPa`.
consteval Pressure operator""_hPa(unsigned long long v) {
    if (v < 300 || v > 1100) pressure_outside_physical_range();
    return Pressure{static_cast<float>(v)};
}
/// @brief A pressure-delta literal, e.g. `-1.4_dhPa`. Not range-checked: any
/// delta is physically possible.
consteval PressureDelta operator""_dhPa(long double v) { return PressureDelta{static_cast<float>(v)}; }

/// @brief A temperature literal, e.g. `21.5_degC`. Compile error outside -90..60 degC.
consteval Temperature operator""_degC(long double v) {
    if (v < -90.0L || v > 60.0L) temperature_outside_physical_range();
    return Temperature{static_cast<float>(v)};
}
/// @brief A temperature-delta literal, e.g. `2.0_ddegC`. Not range-checked.
consteval TemperatureDelta operator""_ddegC(long double v) { return TemperatureDelta{static_cast<float>(v)}; }

/// @brief An altitude literal, e.g. `37.5_m`. Compile error outside -430..5000 m
/// (from the Dead Sea shore to a high mountain station).
consteval Altitude operator""_m(long double v) {
    if (v < -430.0L || v > 5000.0L) altitude_outside_physical_range();
    return Altitude{static_cast<float>(v)};
}

}  // namespace literals
}  // namespace wx
