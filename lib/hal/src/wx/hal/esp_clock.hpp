// The ESP32's 64-bit microsecond timer as a std::chrono clock.
//
// It is steady (never jumps), so all scheduling uses it. Wall-clock time from
// NTP (std::chrono::system_clock) can jump when it syncs, so it only stamps
// readings. Because they are different clock types, subtracting a time point
// of one from the other does not compile.
#pragma once

#include <chrono>
#include <cstdint>

#include <esp_timer.h>

namespace wx::hal {

struct EspClock {
    using rep = std::int64_t;
    using period = std::micro;
    using duration = std::chrono::duration<rep, period>;
    using time_point = std::chrono::time_point<EspClock>;
    static constexpr bool is_steady = true;

    [[nodiscard]] static time_point now() noexcept { return time_point{duration{esp_timer_get_time()}}; }
};

}  // namespace wx::hal
