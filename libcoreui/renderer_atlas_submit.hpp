#pragma once

#include "d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "utility/log.hpp"

namespace corehost::window::renderer_atlas_submit
{
inline bool submit(d3d12ui::d3d12_window_renderer &renderer, renderer_glyph_cache &glyphs,
                  renderer_quad_cache &quads)
{
    if (renderer.device_lost())
    {
        return false;
    }
    if (glyphs.atlas_dirty())
    {
        renderer.set_text_texture(glyphs.atlas_pixels(), glyphs.atlas_size(), glyphs.atlas_size());
        glyphs.clear_atlas_dirty();
    }
    quads.submit(renderer);

    if (glyphs.color_atlas_dirty())
    {
        renderer.set_color_text_texture(glyphs.color_atlas_pixels(), glyphs.color_atlas_size(),
                                        glyphs.color_atlas_size());
        glyphs.clear_color_atlas_dirty();
    }

    glyphs.prune_images(renderer);
    LOG2("image cache textures=%zu quads=%zu", glyphs.image_count(), quads.image_count());
    return !renderer.device_lost();
}
} // namespace corehost::window::renderer_atlas_submit
