#pragma once

#include <atomic>
#include <cstddef>

namespace corehost::window
{
// Viewport/scroll state owned by the renderer worker's scroll model.
struct renderer_scroll_state
{
    double pixels{};
    double fraction{};
    double view_pixels{};
    float client_width{};
    float client_height{};
    float scrollbar_expand{};
    std::size_t display_rows{};
    std::size_t history_size{};
    std::atomic<std::size_t> current_row{};
    bool scrollbar_hovered{};
    bool scrollbar_animation_active{};
    bool at_top{};
    bool at_bottom{true};
};
} // namespace corehost::window
