#pragma once

#include "config.hpp"
#include "console_theme.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "screen_buffer.hpp"

#include <algorithm>
#include <cmath>
#include <span>

namespace corehost::window::overlay
{
inline void append_cursor_quad(renderer_quad_cache &quads, const screen::cursor_state &cursor,
                               const config::cursor_config &config, std::span<const screen::cell> cells,
                               const screen::style_table &styles, std::size_t columns, std::size_t rows,
                               float cell_width, float cell_height, const config::color_scheme &scheme,
                               const config::console_palette &palette, float atlas_size)
{
    const auto cell_left = static_cast<float>(cursor.x) * cell_width;
    const auto cell_top = static_cast<float>(cursor.y) * cell_height;
    auto cursor_left = cell_left;
    auto cursor_top = cell_top;
    auto cursor_width = cell_width;
    auto cursor_height = cell_height;
    auto cursor_style = cursor.style;
    switch (config.style)
    {
    case config::cursor_style::beam:
        cursor_style = screen::cursor_style::bar;
        break;
    case config::cursor_style::block:
        cursor_style = screen::cursor_style::block;
        break;
    case config::cursor_style::underline:
    case config::cursor_style::double_underline:
        cursor_style = screen::cursor_style::underline;
        break;
    case config::cursor_style::hollow_block:
    case config::cursor_style::vintage:
    case config::cursor_style::automatic:
        break;
    }
    switch (cursor_style)
    {
    case screen::cursor_style::underline:
        cursor_height = std::max(1.0f, cell_height * static_cast<float>(cursor.size) / 100.0f);
        cursor_top = cell_top + cell_height - cursor_height;
        break;
    case screen::cursor_style::bar:
        cursor_width = std::max(1.0f, std::floor(cell_width * static_cast<float>(cursor.size) / 200.0f));
        break;
    case screen::cursor_style::block:
    default:
        break;
    }

    const auto sample = 0.5f / atlas_size;
    config::console_color cursor_color = scheme.cursor;
    if (cursor.x < columns && cursor.y < rows)
    {
        cursor_color = foreground_color(styles.at(cells[cursor.y * columns + cursor.x].style()), palette);
    }

    d3d12ui::text_quad cursor_quad{
        .x = cursor_left,
        .y = cursor_top,
        .width = cursor_width,
        .height = cursor_height,
        .u0 = sample,
        .v0 = sample,
        .u1 = sample,
        .v1 = sample,
    };
    quad_utils::set_tint(cursor_quad, cursor_color);
    quads.mark_cursor();
    quads.append_text(cursor_quad);
}
} // namespace corehost::window::overlay
