#pragma once

#include "config.hpp"
#include "console_theme.hpp"
#include "text_engine.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cstddef>

namespace corehost::renderer_config
{
inline const config::color_scheme &select_scheme(const config::color_config &color, bool dark) noexcept
{
    return (color.mode == config::theme_mode::light || (color.mode == config::theme_mode::auto_mode && !dark))
               ? color.light
               : color.dark;
}

inline std::array<uitext::font_fallback_entry, config::max_font_fallbacks> make_fallback_families(
    const config::font_config &config) noexcept
{
    std::array<uitext::font_fallback_entry, config::max_font_fallbacks> result{};
    const auto count = std::min(config.family_fallback_list.count, config::max_font_fallbacks);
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

inline std::size_t make_fallback_count(const config::font_config &config) noexcept
{
    return std::clamp<std::size_t>(config.family_fallback_list.count, 1, config::max_font_fallbacks);
}
} // namespace corehost::renderer_config
