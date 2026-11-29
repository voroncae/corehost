#pragma once

#include "config.hpp"
#include "d3d12_window_renderer.hpp"
#include "text_engine.hpp"
#include "renderer_glyph_cache.hpp"
#include "win32/event.hpp"
#include "utility/log.hpp"

#include <winrt/base.h>

#include <array>
#include <Windows.h>

namespace corehost::window::renderer_device_recovery
{
inline void apply_text_correction(d3d12ui::d3d12_window_renderer &renderer, uitext::text_engine &text,
                                  const font_config &font)
{
    float contrast = 0.0f;
    std::array<float, 4> gamma_ratios{};
    if (font_turning_contrast(font.turning))
    {
        contrast = text.grayscale_enhanced_contrast();
    }
    if (font_turning_gamma(font.turning))
    {
        gamma_ratios = text.gamma_ratios();
    }
    renderer.set_text_correction(contrast, gamma_ratios);
}

inline bool is_device_lost_error(const winrt::hresult_error &error) noexcept
{
    const auto result = static_cast<HRESULT>(error.code());
    return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET || result == DXGI_ERROR_DEVICE_HUNG ||
           result == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}
inline bool recover_renderer(d3d12ui::d3d12_window_renderer &renderer, HWND window, uitext::text_engine &text,
                             renderer_glyph_cache &glyphs, const font_config &font, const console_palette &palette,
                             bool transparent, bool &force_full, win32::event &stop_event)
{
    static constexpr std::array<DWORD, 4> retry_delays{0, 500, 2000, 8000};
    for (const auto delay : retry_delays)
    {
        if (delay != 0)
        {
            const auto wait = win32::wait_one(stop_event, delay);
            if (wait.signaled() || wait.abandoned())
                return false;
        }

        LOG2("device lost recovery attempt delay=%u", static_cast<unsigned>(delay));
        try
        {
            renderer.reset();
            renderer.initialize(window);
            apply_text_correction(renderer, text, font);
            const auto &clear = palette.default_background;
            renderer.set_clear_color(static_cast<float>(clear.r) / 255.0f, static_cast<float>(clear.g) / 255.0f,
                                     static_cast<float>(clear.b) / 255.0f, transparent ? 0.0f : 1.0f);
            glyphs.atlas.reset();
            glyphs.color_atlas.mark_dirty();
            force_full = true;
            LOG2("device lost recovery succeeded delay=%u", static_cast<unsigned>(delay));
            return true;
        }
        catch (const winrt::hresult_error &error)
        {
            LOG2("device lost recovery failed delay=%u hr=%08x", static_cast<unsigned>(delay),
                 static_cast<unsigned>(error.code()));
        }
    }
    return false;
}
} // namespace corehost::window::renderer_device_recovery
