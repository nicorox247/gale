// Fixed-capacity history with explicit gaps.
//
// Every tick pushes exactly one slot, even when the sensor read failed (an
// empty slot). That keeps "k slots back" equal to "k sample periods ago",
// which the pressure-tendency features depend on.
#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace wx {

template <class T, std::size_t N>
class StaticRingBuffer {
    static_assert(N > 0, "a ring buffer needs at least one slot");

public:
    constexpr void push(std::optional<T> item) noexcept {
        slots_[head_] = item;
        head_ = (head_ + 1) % N;
        if (count_ < N) ++count_;
    }

    // The slot pushed `steps_back` ticks ago (0 = latest). Empty if that tick
    // was a failed read or lies beyond the history we hold.
    [[nodiscard]] constexpr std::optional<T> back(std::size_t steps_back) const noexcept {
        if (steps_back >= count_) return std::nullopt;
        return slots_[(head_ + N - 1 - steps_back) % N];
    }

    constexpr void clear() noexcept {
        slots_ = {};
        head_ = 0;
        count_ = 0;
    }

    [[nodiscard]] constexpr std::size_t size() const noexcept { return count_; }
    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return N; }

private:
    std::array<std::optional<T>, N> slots_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

}  // namespace wx
