/// @file
/// @brief `FixedText<MaxLength>`: text of bounded length in a fixed buffer —
/// no heap, always zero-terminated.
///
/// `assign()` refuses text that does not fit instead of truncating it. A
/// Wi-Fi password or access token cut short by one character fails later,
/// far from the cause; refusing it at the point of entry names the problem.
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace wx {

/// @brief Fixed-capacity, always-null-terminated text storage.
/// @tparam MaxLength The longest string `assign()` will accept, in bytes
/// (not counting the terminator).
template <std::size_t MaxLength>
class FixedText {
public:
    constexpr FixedText() noexcept = default;

    /// @brief The fixed capacity `MaxLength`.
    [[nodiscard]] static constexpr std::size_t max_length() noexcept { return MaxLength; }

    /// @brief Replaces the contents with `text`.
    /// @return `false`, leaving the contents unchanged, if `text` is longer
    /// than `MaxLength` or contains a zero byte.
    [[nodiscard]] constexpr bool assign(std::string_view text) noexcept {
        if (text.size() > MaxLength || text.find('\0') != std::string_view::npos) return false;
        for (std::size_t i = 0; i < text.size(); ++i) chars_[i] = text[i];
        chars_[text.size()] = '\0';
        size_ = text.size();
        return true;
    }

    /// @brief Empties the contents.
    constexpr void clear() noexcept {
        chars_[0] = '\0';
        size_ = 0;
    }

    /// @brief The current contents, as a view (no terminator included).
    [[nodiscard]] constexpr std::string_view view() const noexcept { return {chars_.data(), size_}; }
    /// @brief The current contents, as a null-terminated C string.
    [[nodiscard]] constexpr const char* c_str() const noexcept { return chars_.data(); }
    /// @brief Whether the current contents are empty.
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }
    /// @brief The current contents' length, not counting the terminator.
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }

    /// @brief For C APIs that fill a buffer directly: the whole backing
    /// array, terminator included. Call `sync_size()` afterwards.
    [[nodiscard]] constexpr char* buffer() noexcept { return chars_.data(); }
    /// @brief The backing array's size (`MaxLength + 1`, for the terminator).
    [[nodiscard]] static constexpr std::size_t buffer_size() noexcept { return MaxLength + 1; }
    /// @brief Recomputes `size()` after a C API wrote directly into `buffer()`.
    constexpr void sync_size() noexcept {
        chars_[MaxLength] = '\0';
        size_ = std::string_view{chars_.data()}.size();
    }

private:
    std::array<char, MaxLength + 1> chars_{};
    std::size_t size_ = 0;
};

}  // namespace wx
