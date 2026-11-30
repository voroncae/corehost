#pragma once

#include "config.hpp"
#include "console_theme.hpp"
#include "text_engine.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace corehost::window::renderer_config
{
inline const color_scheme &select_scheme(const color_config &color, bool dark) noexcept
{
    return (color.mode == theme_mode::light || (color.mode == theme_mode::auto_mode && !dark)) ? color.light
                                                                                               : color.dark;
}

inline std::array<uitext::font_fallback_entry, max_font_fallbacks> make_fallback_families(
    const font_config &config) noexcept
{
    std::array<uitext::font_fallback_entry, max_font_fallbacks> result{};
    const auto count = std::min(config.family_fallback_list.count, max_font_fallbacks);
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto &entry = config.family_fallback_list.entries[i];
        result[i] = uitext::font_fallback_entry{
            entry.family,
            DWRITE_UNICODE_RANGE{entry.range.first, entry.range.last},
        };
    }
    return result;
}

inline std::size_t make_fallback_count(const font_config &config) noexcept
{
    return std::clamp<std::size_t>(config.family_fallback_list.count, 1, max_font_fallbacks);
}
} // namespace corehost::window::renderer_config
