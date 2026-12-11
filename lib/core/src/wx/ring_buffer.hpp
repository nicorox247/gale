/// @file
/// @brief `StaticRingBuffer<T, N>`: a fixed-capacity circular history buffer
/// with explicit gaps and zero heap allocation.
#pragma once

#include <array>
#include <cstddef>
#include <optional>

namespace wx {

/// @brief A fixed-capacity ring buffer of `N` slots, each either a `T` or an
/// explicit gap.
///
/// Every tick pushes exactly one slot, even when the sensor read failed (an
/// empty slot). That keeps "k slots back" equal to "k sample periods ago",
/// which the pressure-tendency features depend on.
/// @tparam T The element type (e.g. `wx::Reading`).
/// @tparam N The fixed capacity, in slots. Must be greater than zero.
template <class T, std::size_t N>
class StaticRingBuffer {
    static_assert(N > 0, "a ring buffer needs at least one slot");

public:
    /// @brief Pushes one slot (a value, or `std::nullopt` for a failed/missing
    /// tick), overwriting the oldest slot once the buffer is full.
    constexpr void push(std::optional<T> item) noexcept {
        slots_[head_] = item;
        head_ = (head_ + 1) % N;
        if (count_ < N) ++count_;
    }

    /// @brief The slot pushed `steps_back` ticks ago (0 = latest).
    /// @return The stored value, or `std::nullopt` if that tick was a failed
    /// read or lies beyond the history currently held.
    [[nodiscard]] constexpr std::optional<T> back(std::size_t steps_back) const noexcept {
        if (steps_back >= count_) return std::nullopt;
        return slots_[(head_ + N - 1 - steps_back) % N];
    }

    /// @brief Discards all held history, as if freshly constructed.
    constexpr void clear() noexcept {
        slots_ = {};
        head_ = 0;
        count_ = 0;
    }

    /// @brief How many slots are currently held (0..`capacity()`).
    [[nodiscard]] constexpr std::size_t size() const noexcept { return count_; }
    /// @brief The fixed capacity `N`, in slots.
    [[nodiscard]] static constexpr std::size_t capacity() noexcept { return N; }

private:
    std::array<std::optional<T>, N> slots_{};
    std::size_t head_ = 0;
    std::size_t count_ = 0;
};

}  // namespace wx
