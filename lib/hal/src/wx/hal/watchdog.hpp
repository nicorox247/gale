// Reset the board if loop() stops coming back.
//
// Arduino does not watch the loop task by default, so a hang would sit there
// until someone power-cycled the board. With the watchdog armed, a hang
// becomes a reset; and a reset of a new, unconfirmed OTA image makes the
// bootloader roll it back (see ota.hpp).
#pragma once

#include <chrono>
#include <cstdint>

#include <esp32-hal.h>
#include <esp_task_wdt.h>
#include <sdkconfig.h>

namespace wx::hal {

// `timeout` must exceed the longest blocking step in loop(): one HTTP
// request's network timeout, or one chunk of a firmware download (which
// feeds the watchdog between chunks).
[[nodiscard]] inline bool arm_loop_watchdog(std::chrono::seconds timeout) noexcept {
    std::uint32_t idle_cores = 0;  // keep the idle-task checks the framework was built with
#ifdef CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU0
    idle_cores |= 1u << 0;
#endif
#ifdef CONFIG_ESP_TASK_WDT_CHECK_IDLE_TASK_CPU1
    idle_cores |= 1u << 1;
#endif
    const esp_task_wdt_config_t config{
        .timeout_ms = static_cast<std::uint32_t>(std::chrono::milliseconds{timeout}.count()),
        .idle_core_mask = idle_cores,
        .trigger_panic = true,  // panic -> reset
    };
    if (esp_task_wdt_reconfigure(&config) != ESP_OK) return false;
    enableLoopWDT();  // Arduino then feeds it after every loop() iteration
    return true;
}

// For long operations inside one loop() iteration.
inline void feed_watchdog() noexcept { (void)esp_task_wdt_reset(); }

}  // namespace wx::hal
