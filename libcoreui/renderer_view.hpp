#pragma once

#include "console.hpp"

#include "image.hpp"
#include "screen_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace corehost::window
{

struct renderer_cell
{
    screen::cell value;
    std::u16string cluster;
};

struct renderer_row
{
    std::vector<renderer_cell> cells;
};

struct renderer_image
{
    screen::image_fragment fragment;
    screen::image_pixels pixels;
    std::uint64_t generation{};
};

struct renderer_view
{
    std::size_t width{};
    std::size_t height{};
    std::vector<renderer_row> rows;
    std::vector<renderer_image> images;
    screen::cursor_state cursor;
    screen::selection_range selection;
    std::u16string title;
    std::u16string composition;
    bool focused{};
    double scroll_pixels{};
    std::size_t history_size{};
    float cell_width{};
    float cell_height{};

    [[nodiscard]] bool selection_contains(std::size_t x, std::size_t y) const noexcept
    {
        return selection.active && selection.contains(x, y);
    }

    [[nodiscard]] const screen::image_fragment *image_of(const screen::cell &value) const noexcept
    {
        const auto id = value.image_fragment_id();
        return id < images.size() ? &images[id].fragment : nullptr;
    }

    [[nodiscard]] const screen::image_pixels *image_pixels(std::uint32_t image_id) const noexcept
    {
        const auto found = std::find_if(images.begin(), images.end(),
                                        [image_id](const renderer_image &image) {
                                            return image.fragment.image_id == image_id;
                                        });
        return found == images.end() ? nullptr : &found->pixels;
    }
};

// Full renderer snapshot. The renderer consumes this instead of console&.
[[nodiscard]] inline renderer_view capture_renderer_view(console &source)
{
    renderer_view view;
    view.width = source.buffer().width();
    view.height = source.buffer().height();
    view.rows.resize(view.height);
    for (std::size_t y = 0; y < view.height; ++y)
    {
        auto &row = view.rows[y];
        row.cells.resize(view.width);
        for (std::size_t x = 0; x < view.width; ++x)
        {
            const auto &cell = source.buffer().at(x, y);
            auto &target = row.cells[x];
            target.value = cell;
            const auto cluster = source.buffer().cluster_of(y, cell);
            target.cluster.assign(cluster.begin(), cluster.end());
        }
    }

    const auto &table = source.buffer().images();
    view.images.reserve(table.size());
    for (std::uint32_t id = 0; id < table.size(); ++id)
    {
        renderer_image image;
        image.fragment = table.at(id);
        image.generation = table.generation(id);
        if (const auto *pixels = table.pixels(id); pixels != nullptr)
        {
            image.pixels = *pixels;
        }
        view.images.push_back(std::move(image));
    }

    view.cursor = source.state().cursor();
    view.selection = source.selection();
    view.title = source.state().title;
    view.composition.assign(source.ime_composition());
    view.focused = source.has_focus();
    view.scroll_pixels = source.scroll_pixels();
    view.history_size = source.history_size();
    view.cell_width = source.cell_width();
    view.cell_height = source.cell_height();
    return view;
}

} // namespace corehost::window