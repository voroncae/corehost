#pragma once

#include "screen_buffer.hpp"

#include <cstddef>
#include <vector>

namespace corehost::window
{
// Persistent row-granular state for the renderer worker.
struct renderer_row_cache
{
    std::vector<screen::cell> cell_state;
    std::vector<screen::row_block> updates;
    std::vector<screen::row_block> scroll_rows;
    screen::style_table styles;
    screen::grapheme_store graphemes;
    std::vector<std::size_t> dirty_rows;
    bool dirty_full{true};
};
} // namespace corehost::window
