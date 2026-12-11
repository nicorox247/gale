// Backfill URL derivation and plain-text line parsing for boot-time history
// hydration from the receiver (server/receiver.py's GET /backfill).
//
// Wire format: one line per sample slot, oldest first:
//   <temp_c>,<rh_pct>,<p_hpa>   e.g. "12.34,55.12,1013.2500"
//   -                           explicit gap (no reading near that slot)
//
// Zero heap allocation so it runs cleanly on the ESP32-S3 and is unit-tested
// on the host.
#pragma once

#include <array>
#include <cmath>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <optional>
#include <span>
#include <string_view>

#include "reading.hpp"

namespace wx {

namespace backfill_detail {

[[nodiscard]] inline std::string_view trim(std::string_view s) noexcept {
    while (!s.empty() && (s.front() == ' ' || s.front() == '\t' || s.front() == '\r' || s.front() == '\n')) {
        s.remove_prefix(1);
    }
    while (!s.empty() && (s.back() == ' ' || s.back() == '\t' || s.back() == '\r' || s.back() == '\n')) {
        s.remove_suffix(1);
    }
    return s;
}

[[nodiscard]] inline std::optional<float> parse_float(std::string_view s) noexcept {
    s = trim(s);
    if (s.empty() || s.size() >= 32) return std::nullopt;
    std::array<char, 32> buf{};
    std::memcpy(buf.data(), s.data(), s.size());
    buf[s.size()] = '\0';

    char* end = nullptr;
    const float value = std::strtof(buf.data(), &end);
    if (end != buf.data() + s.size() || !std::isfinite(value)) return std::nullopt;
    return value;
}

}  // namespace backfill_detail

// Derives the receiver's /backfill URL from `upload_url` (which must end in
// "/ingest"). Writes a null-terminated URL into `out` and returns a view of it,
// or nullopt if `upload_url` is not a receiver endpoint or the URL does not fit.
[[nodiscard]] inline std::optional<std::string_view> make_backfill_url(
    std::string_view upload_url, std::string_view device, std::size_t slots, std::int64_t now_unix_s,
    std::int64_t step_s, std::span<char> out) noexcept {
    constexpr std::string_view kSuffix = "/ingest";
    if (device.empty() || slots == 0 || now_unix_s <= 0 || step_s <= 0) return std::nullopt;
    if (upload_url.size() <= kSuffix.size() || !upload_url.ends_with(kSuffix)) return std::nullopt;

    const std::string_view base = upload_url.substr(0, upload_url.size() - kSuffix.size());
    const int n = std::snprintf(
        out.data(), out.size(), "%.*s/backfill?device=%.*s&minutes=%zu&now=%lld&step=%lld",
        static_cast<int>(base.size()), base.data(), static_cast<int>(device.size()), device.data(), slots,
        static_cast<long long>(now_unix_s), static_cast<long long>(step_s));
    if (n < 0 || static_cast<std::size_t>(n) >= out.size()) return std::nullopt;
    return std::string_view{out.data(), static_cast<std::size_t>(n)};
}

// Parses one backfill line into a Reading, or nullopt for a gap ("-") or
// malformed / implausible line.
[[nodiscard]] inline std::optional<Reading> parse_backfill_line(std::string_view line) noexcept {
    line = backfill_detail::trim(line);
    if (line.empty() || line == "-") return std::nullopt;

    const std::size_t c1 = line.find(',');
    if (c1 == std::string_view::npos) return std::nullopt;
    const std::size_t c2 = line.find(',', c1 + 1);
    if (c2 == std::string_view::npos) return std::nullopt;
    if (line.find(',', c2 + 1) != std::string_view::npos) return std::nullopt;

    const auto temp = backfill_detail::parse_float(line.substr(0, c1));
    const auto rh = backfill_detail::parse_float(line.substr(c1 + 1, c2 - c1 - 1));
    const auto pres = backfill_detail::parse_float(line.substr(c2 + 1));
    if (!temp || !rh || !pres) return std::nullopt;

    const Reading r{
        .temperature = Temperature{*temp},
        .humidity = RelHumidity{*rh},
        .pressure = Pressure{*pres},
        .gas = GasResistance{0.0f},
    };
    if (!plausible(r)) return std::nullopt;
    return r;
}

}  // namespace wx
