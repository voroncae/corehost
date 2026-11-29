#pragma once

#include "utility/raw_buffer.hpp"
#include "d3d12_window_renderer.hpp"

#include <cstddef>
#include <limits>

namespace corehost::window
{
// Per-frame quad storage shared by the worker's quad builder and renderer submit.
struct renderer_quad_cache
{
    utility::raw_byte_vector<d3d12ui::text_quad> text;
    utility::raw_byte_vector<d3d12ui::text_quad> color;
    utility::raw_byte_vector<d3d12ui::image_quad> image;
    std::size_t cursor_index{std::numeric_limits<std::size_t>::max()};
};
} // namespace corehost::window
