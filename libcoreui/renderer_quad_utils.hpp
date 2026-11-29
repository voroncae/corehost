#pragma once

#include "console_theme.hpp"
#include "d3d12_window_renderer.hpp"
#include "screen_buffer.hpp"
#include "utility/raw_buffer.hpp"

namespace corehost::window::quad_utils
{
inline void set_tint(d3d12ui::text_quad &quad, console_color color, float alpha = 1.0f) noexcept
{
    quad.r = static_cast<float>(color.r) / 255.0f;
    quad.g = static_cast<float>(color.g) / 255.0f;
    quad.b = static_cast<float>(color.b) / 255.0f;
    quad.a = alpha;
}

inline bool has_attribute(const screen::text_style &style, screen::text_style_attribute attribute) noexcept
{
    return (style.attributes & screen::text_style_attribute_bit(attribute)) != 0;
}

inline void add_line_quad(utility::raw_byte_vector<d3d12ui::text_quad> &quads, float x, float y, float width,
                          float height, console_color color, float sample, float alpha) noexcept
{
    d3d12ui::text_quad quad{
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .u0 = sample,
        .v0 = sample,
        .u1 = sample,
        .v1 = sample,
    };
    set_tint(quad, color, alpha);
    quads.push_back(quad);
}

inline void add_mask_quad(utility::raw_byte_vector<d3d12ui::text_quad> &quads, float x, float y, float width,
                          float height, float u0, float v0, float u1, float v1, console_color color, float alpha)
{
    d3d12ui::text_quad quad{
        .x = x,
        .y = y,
        .width = width,
        .height = height,
        .u0 = u0,
        .v0 = v0,
        .u1 = u1,
        .v1 = v1,
    };
    set_tint(quad, color, alpha);
    quads.push_back(quad);
}

inline bool same_selection(const screen::selection_range &left, const screen::selection_range &right) noexcept
{
    return left.active == right.active && left.anchor_x == right.anchor_x && left.anchor_y == right.anchor_y &&
           left.caret_x == right.caret_x && left.caret_y == right.caret_y && left.mode == right.mode;
}

inline bool same_cursor(const screen::cursor_state &left, const screen::cursor_state &right) noexcept
{
    return left.x == right.x && left.y == right.y && left.visible == right.visible && left.size == right.size &&
           left.style == right.style;
}
} // namespace corehost::window::quad_utils
