#pragma once

#include "config.hpp"
#include "console_theme.hpp"
#include "d3d12_window_renderer.hpp"
#include "renderer_atlas_submit.hpp"
#include "renderer_device_recovery.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "text_engine.hpp"
#include "win32/event.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace corehost::window
{
// Owns the D3D window renderer and the presentation policy around it. The
// worker requests frames through this class instead of touching the renderer
// or device-recovery routines directly.
class renderer_presenter final
{
  public:
    renderer_presenter() = default;
    renderer_presenter(const renderer_presenter &) = delete;
    renderer_presenter &operator=(const renderer_presenter &) = delete;

    d3d12ui::device_result initialize(HWND window, uitext::text_engine &text, const font_config &font,
                                      const console_palette &palette)
    {
        const auto result = renderer_.initialize(window);
        if (result != d3d12ui::device_result::success)
        {
            return result;
        }
        renderer_device_recovery::apply_text_correction(renderer_, text, font);
        apply_clear_color(palette);
        (void)renderer_.render();
        return d3d12ui::device_result::success;
    }

    void set_transparent(bool transparent) noexcept
    {
        transparent_ = transparent;
    }

    void resize(UINT width, UINT height)
    {
        renderer_.resize(width, height);
    }

    // Returns true when a client-size sample is available.
    [[nodiscard]] bool sample_client_size(HWND window, UINT &width, UINT &height) const noexcept
    {
        RECT client{};
        if (::GetClientRect(window, &client) == FALSE)
        {
            return false;
        }
        width = static_cast<UINT>(client.right - client.left);
        height = static_cast<UINT>(client.bottom - client.top);
        return true;
    }

    [[nodiscard]] bool upload_image(std::uint32_t image_id, std::span<const std::uint8_t> rgba, std::uint32_t width,
                                    std::uint32_t height)
    {
        return renderer_.set_image_texture(image_id, rgba, width, height) == d3d12ui::device_result::success;
    }

    d3d12ui::device_result present_base(renderer_glyph_cache &glyphs, renderer_quad_cache &quads,
                                        const std::optional<RECT> &dirty)
    {
        if (dirty)
        {
            renderer_.set_present_dirty_rect(*dirty);
        }
        renderer_atlas_submit::submit(renderer_, glyphs, quads);
        return d3d12ui::checked_result(renderer_.render());
    }

    d3d12ui::device_result present_overlay(const renderer_quad_cache &quads)
    {
        renderer_.set_overlay_text_quads(quads.text_quads());
        return d3d12ui::checked_result(renderer_.render_overlay());
    }

    [[nodiscard]] bool recover_device(HWND window, uitext::text_engine &text, renderer_glyph_cache &glyphs,
                                      const font_config &font, const console_palette &palette,
                                      win32::event &stop_event)
    {
        return renderer_device_recovery::recover_renderer(renderer_, window, text, glyphs, font, palette, transparent_,
                                                          full_redraw_, stop_event);
    }

    [[nodiscard]] bool take_full_redraw() noexcept
    {
        const bool value = full_redraw_;
        full_redraw_ = false;
        return value;
    }

    void reset() noexcept
    {
        renderer_.reset();
    }

  private:
    void apply_clear_color(const console_palette &palette)
    {
        const auto &clear = palette.default_background;
        renderer_.set_clear_color(static_cast<float>(clear.r) / 255.0f, static_cast<float>(clear.g) / 255.0f,
                                  static_cast<float>(clear.b) / 255.0f, transparent_ ? 0.0f : 1.0f);
    }

    d3d12ui::d3d12_window_renderer renderer_;
    bool transparent_{};
    bool full_redraw_{};
};
} // namespace corehost::window
