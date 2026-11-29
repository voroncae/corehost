#pragma once

#include <string>
#include <string_view>
#include <type_traits>

namespace corehost::utility
{

// Win32 ABI strings use wchar_t. Corehost owns text in char16_t containers and
// converts only at the API boundary. These helpers are intentionally explicit
// so hot callers can reuse a persistent win32_string_scratch instead of
// allocating a temporary std::wstring per call.
static_assert(sizeof(wchar_t) == sizeof(char16_t), "Win32 wchar_t and char16_t must have the same width");

[[nodiscard]] inline std::wstring to_win32(std::u16string_view text)
{
    std::wstring result;
    result.reserve(text.size());
    for (const auto ch : text)
        result.push_back(static_cast<wchar_t>(ch));
    return result;
}

[[nodiscard]] inline std::u16string from_win32(std::wstring_view text)
{
    std::u16string result;
    result.reserve(text.size());
    for (const auto ch : text)
        result.push_back(static_cast<char16_t>(ch));
    return result;
}

// Persistent ABI conversion buffer. set() keeps capacity between calls, which
// matters for high-frequency paths such as window titles and registry reads.
class win32_string_scratch final
{
  public:
    [[nodiscard]] std::wstring_view set(std::u16string_view text)
    {
        buffer_.clear();
        buffer_.reserve(text.size());
        for (const auto ch : text)
            buffer_.push_back(static_cast<wchar_t>(ch));
        return buffer_;
    }

    [[nodiscard]] std::wstring_view view() const noexcept
    {
        return buffer_;
    }

    [[nodiscard]] const wchar_t *c_str() const noexcept
    {
        return buffer_.c_str();
    }

    [[nodiscard]] std::wstring &string() noexcept
    {
        return buffer_;
    }

  private:
    std::wstring buffer_;
};

} // namespace corehost::utility