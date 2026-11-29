#pragma once

#include "cell_atlas.hpp"
#include "color_cell_atlas.hpp"
#include "text_engine.hpp"

#include <cstdint>
#include <flat_map>
#include <flat_set>

namespace corehost::window
{
// Glyph/color atlas plus the per-frame image visibility/generation state.
struct renderer_glyph_cache
{
    explicit renderer_glyph_cache(uitext::text_engine &text) noexcept : atlas{text}, color_atlas{text}
    {
    }

    uitext::cell_atlas atlas;
    uitext::color_cell_atlas color_atlas;
    std::flat_set<std::uint32_t> drawn_images;
    std::flat_set<std::uint32_t> visible_images;
    std::flat_map<std::uint32_t, std::uint64_t> image_generations;
};
} // namespace corehost::window
