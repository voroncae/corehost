#pragma once

#include "d3d12_window_renderer.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "utility/log.hpp"

namespace corehost::window::renderer_atlas_submit
{
inline void submit(d3d12ui::d3d12_window_renderer &renderer, renderer_glyph_cache &glyphs,
                   renderer_quad_cache &quads)
{
    if (glyphs.atlas.dirty())
    {
        renderer.set_text_texture(glyphs.atlas.pixels(), glyphs.atlas.size(), glyphs.atlas.size());
        glyphs.atlas.clear_dirty();
    }
    renderer.set_text_quads(quads.text);

    if (glyphs.color_atlas.dirty())
    {
        renderer.set_color_text_texture(glyphs.color_atlas.pixels(), glyphs.color_atlas.size(),
                                        glyphs.color_atlas.size());
        glyphs.color_atlas.clear_dirty();
    }
    renderer.set_color_text_quads(quads.color);

    for (auto it = glyphs.image_generations.begin(); it != glyphs.image_generations.end();)
    {
        if (!glyphs.visible_images.contains(it->first))
        {
            renderer.remove_image_texture(it->first);
            it = glyphs.image_generations.erase(it);
        }
        else
        {
            ++it;
        }
    }
    LOG2("image cache textures=%zu quads=%zu", glyphs.image_generations.size(), quads.image.size());
    renderer.set_image_quads(quads.image);
}
} // namespace corehost::window::renderer_atlas_submit
