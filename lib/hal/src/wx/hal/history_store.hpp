// Keeps the Zambretti pressure-trend ring buffer across reboots, in flash
// (NVS), so a reboot does not reset its 3-hour trend window back to zero.
//
// Stored and restored as raw bytes: wx::StaticRingBuffer<wx::Reading, N> has
// no pointers, so a plain copy round-trips it. Saved periodically, not on
// every push, to limit flash wear; the caller decides the interval.
#pragma once

#include <cstddef>
#include <cstdint>

namespace wx::hal {

// Stores `size` bytes from `data` plus the time they were saved. Returns
// false on a storage error; the caller decides whether that matters (the
// in-memory history is unaffected either way).
bool save_history(const void* data, std::size_t size, std::int64_t unix_s) noexcept;

// Restores into `data` (exactly `size` bytes) if a snapshot of that exact
// size exists and is no older than `max_age_s`. A size mismatch (e.g. a
// firmware update changed the Reading layout) or a stale snapshot (the
// board was off for a while) are both treated as "nothing usable": `data`
// is left untouched and this returns false.
[[nodiscard]] bool load_history(void* data, std::size_t size, std::int64_t now_unix_s,
                                 std::int64_t max_age_s) noexcept;

}  // namespace wx::hal
