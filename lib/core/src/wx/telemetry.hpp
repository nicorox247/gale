// Packet -> one line of JSON, written into a caller-owned buffer (no heap).
//
// Exhibit 5 baseline: this uses snprintf, with every argument cast to the
// exact type its specifier expects. The planned upgrade is std::format_to_n,
// which checks the format string against the arguments at compile time.
#pragma once

#include <cstdio>
#include <optional>
#include <span>
#include <string_view>

#include "reading.hpp"

namespace wx {

// Returns the JSON text (a view into `out`), or nullopt if it did not fit.
[[nodiscard]] inline std::optional<std::string_view> to_json(const Packet& p, std::string_view device,
                                                             std::span<char> out) noexcept {
    int n = 0;
    if (p.result) {
        const Reading& r = *p.result;
        n = std::snprintf(out.data(), out.size(),
                          R"({"device":"%.*s","fw":"%.*s","seq":%lu,"t":%lld,"uptime_ms":%lld,"ok":true,)"
                          R"("temp_c":%.2f,"rh_pct":%.2f,"p_hpa":%.4f,"gas_kohm":%.2f})",
                          static_cast<int>(device.size()), device.data(),
                          static_cast<int>(p.firmware.size()), p.firmware.data(),
                          static_cast<unsigned long>(p.seq), static_cast<long long>(p.unix_s),
                          static_cast<long long>(p.uptime_ms),
                          static_cast<double>(r.temperature.value), static_cast<double>(r.humidity.value),
                          static_cast<double>(r.pressure.value), static_cast<double>(r.gas.value));
    } else {
        const std::string_view err = to_string(p.result.error());
        n = std::snprintf(out.data(), out.size(),
                          R"({"device":"%.*s","fw":"%.*s","seq":%lu,"t":%lld,"uptime_ms":%lld,"ok":false,"error":"%.*s"})",
                          static_cast<int>(device.size()), device.data(),
                          static_cast<int>(p.firmware.size()), p.firmware.data(),
                          static_cast<unsigned long>(p.seq), static_cast<long long>(p.unix_s),
                          static_cast<long long>(p.uptime_ms),
                          static_cast<int>(err.size()), err.data());
    }
    if (n < 0 || static_cast<std::size_t>(n) >= out.size()) return std::nullopt;
    return std::string_view{out.data(), static_cast<std::size_t>(n)};
}

}  // namespace wx
