// Text of bounded length in a fixed buffer: no heap, always zero-terminated.
//
// assign() refuses text that does not fit instead of truncating it. A Wi-Fi
// password or access token cut short by one character fails later, far from
// the cause; refusing it at the point of entry names the problem.
#pragma once

#include <array>
#include <cstddef>
#include <string_view>

namespace wx {

template <std::size_t MaxLength>
class FixedText {
public:
    constexpr FixedText() noexcept = default;

    [[nodiscard]] static constexpr std::size_t max_length() noexcept { return MaxLength; }

    // Replaces the contents. Returns false, leaving the contents unchanged,
    // if `text` is longer than MaxLength or contains a zero byte.
    [[nodiscard]] constexpr bool assign(std::string_view text) noexcept {
        if (text.size() > MaxLength || text.find('\0') != std::string_view::npos) return false;
        for (std::size_t i = 0; i < text.size(); ++i) chars_[i] = text[i];
        chars_[text.size()] = '\0';
        size_ = text.size();
        return true;
    }

    constexpr void clear() noexcept {
        chars_[0] = '\0';
        size_ = 0;
    }

    [[nodiscard]] constexpr std::string_view view() const noexcept { return {chars_.data(), size_}; }
    [[nodiscard]] constexpr const char* c_str() const noexcept { return chars_.data(); }
    [[nodiscard]] constexpr bool empty() const noexcept { return size_ == 0; }
    [[nodiscard]] constexpr std::size_t size() const noexcept { return size_; }

    // For C APIs that fill a buffer: the whole array, terminator included.
    // Call sync_size() afterwards.
    [[nodiscard]] constexpr char* buffer() noexcept { return chars_.data(); }
    [[nodiscard]] static constexpr std::size_t buffer_size() noexcept { return MaxLength + 1; }
    constexpr void sync_size() noexcept {
        chars_[MaxLength] = '\0';
        size_ = std::string_view{chars_.data()}.size();
    }

private:
    std::array<char, MaxLength + 1> chars_{};
    std::size_t size_ = 0;
};

}  // namespace wx
