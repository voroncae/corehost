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

inline bool is_device_lost_result(HRESULT result) noexcept
{
    return result == DXGI_ERROR_DEVICE_REMOVED || result == DXGI_ERROR_DEVICE_RESET || result == DXGI_ERROR_DEVICE_HUNG ||
           result == DXGI_ERROR_DRIVER_INTERNAL_ERROR;
}

inline bool is_device_lost_error(const winrt::hresult_error &error) noexcept
{
    return is_device_lost_result(static_cast<HRESULT>(error.code()));
}
} // namespace corehost::window::renderer_device_recovery
