#pragma once

#include "console.hpp"
#include "console_kernel.hpp"

#include "image.hpp"
#include "screen_buffer.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <utility>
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

// Complete renderer snapshot. It owns a screen/state copy so render_worker can
// be instantiated without console&; scroll/resize are model state, not calls
// back into the console.
class renderer_view final
{
  public:
    renderer_view(std::size_t width, std::size_t height)
        : width{width}, height{height}, screen_{std::make_unique<screen::screen_buffer>(width, height)},
          state_{width, height}
    {
    }

    renderer_view(const renderer_view &) = delete;
    renderer_view &operator=(const renderer_view &) = delete;
    renderer_view(renderer_view &&) noexcept = default;
    renderer_view &operator=(renderer_view &&) noexcept = default;

    [[nodiscard]] screen::screen_buffer &buffer() noexcept
    {
        return *screen_;
    }

    [[nodiscard]] const screen::screen_buffer &buffer() const noexcept
    {
        return *screen_;
    }

    [[nodiscard]] screen::screen_buffer &normal_buffer() noexcept
    {
        if (!normal_)
        {
            normal_ = std::make_unique<screen::screen_buffer>(width, height);
        }
        return *normal_;
    }

    [[nodiscard]] bool alternate_active() const noexcept
    {
        return alternate_active_;
    }

    void set_alternate_active(bool active) noexcept
    {
        alternate_active_ = active;
    }

    [[nodiscard]] screen::console_state &state() noexcept
    {
        return state_;
    }

    [[nodiscard]] const screen::selection_range &selection() const noexcept
    {
        return state_.selection();
    }

    [[nodiscard]] bool selection_contains(std::size_t x, std::size_t y) const noexcept
    {
        return state_.selection().active && state_.selection().contains(x, y);
    }

    [[nodiscard]] const screen::image_fragment *image_of(const screen::cell &value) const noexcept
    {
        const auto id = value.image_fragment_id();
        return id < images.size() ? &images[id].fragment : nullptr;
    }

    [[nodiscard]] const screen::image_pixels *image_pixels(std::uint32_t image_id) const noexcept
    {
        const auto found = std::find_if(images.begin(), images.end(), [image_id](const renderer_image &image) {
            return image.fragment.image_id == image_id;
        });
        return found == images.end() ? nullptr : &found->pixels;
    }

    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return screen_->history_size();
    }

    [[nodiscard]] double scroll_pixels() const noexcept
    {
        return scroll_pixels_;
    }

    [[nodiscard]] float cell_width() const noexcept
    {
        return cell_width_;
    }

    [[nodiscard]] float cell_height() const noexcept
    {
        return cell_height_;
    }

    [[nodiscard]] std::u16string_view ime_composition() const noexcept
    {
        return composition_;
    }

    [[nodiscard]] bool has_focus() const noexcept
    {
        return focused_;
    }

    [[nodiscard]] bool scrollbar_hovered() const noexcept
    {
        return scrollbar_hovered_;
    }

    void set_scroll_row_height(float value) noexcept
    {
        scroll_row_height_ = value > 0.0f ? value : 1.0f;
    }

    void set_cell_metrics(float width, float height) noexcept
    {
        cell_width_ = width;
        cell_height_ = height;
    }

    void scroll_by(double lines) noexcept
    {
        scroll_by_pixels(lines * static_cast<double>(cell_height_));
    }

    void set_selection(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        state_.set_selection(anchor_x, anchor_y, caret_x, caret_y);
    }

    [[nodiscard]] screen::cell cell_at_virtual(std::size_t y, std::size_t x) const
    {
        if (y < screen_->history_size())
        {
            const auto line = screen_->history_line(y);
            return x < line.size() ? line[x] : screen::cell::blank(screen::default_cell_style);
        }
        return screen_->at(x, y - screen_->history_size());
    }

    [[nodiscard]] std::span<const char16_t> cluster_at_virtual(std::size_t y, const screen::cell &value) const
    {
        if (y < screen_->history_size())
        {
            return screen_->history_cluster_of(y, value);
        }
        return screen_->cluster_of(y - screen_->history_size(), value);
    }
    void scroll_by_pixels(double pixels) noexcept
    {
        const auto max = static_cast<double>(history_size()) * scroll_row_height_;
        scroll_pixels_ = std::clamp(scroll_pixels_ + pixels, 0.0, max);
    }

    void set_scroll_pixels(double pixels) noexcept
    {
        const auto max = static_cast<double>(history_size()) * scroll_row_height_;
        scroll_pixels_ = std::clamp(pixels, 0.0, max);
    }

    void set_scrollbar_hovered(bool hovered) noexcept
    {
        scrollbar_hovered_ = hovered;
    }

    void resize(std::size_t new_width, std::size_t new_height)
    {
        screen_->resize(new_width, new_height, state_.default_style, true);
        if (normal_)
        {
            normal_->resize(new_width, new_height, state_.default_style, true);
        }
        state_.resize(new_width, new_height);
        width = new_width;
        height = new_height;
    }

    bool copy_updates(std::vector<screen::row_block> &rows, screen::style_table &styles)
    {
        rows.clear();
        styles = screen_->styles();
        rows.resize(screen_->height());
        for (std::size_t y = 0; y < screen_->height(); ++y)
        {
            rows[y] = screen_->block(y);
        }
        return true;
    }

    void copy_scrolled_rows(std::size_t whole, std::vector<screen::row_block> &rows, screen::style_table &styles,
                            std::size_t extra_rows = 0)
    {
        rows.clear();
        styles = screen_->styles();
        const auto history = screen_->history_size();
        const auto start = history - std::min(whole, history);
        const auto output_rows = screen_->height() + extra_rows;
        const bool show_normal = alternate_active_ && whole != 0 && normal_ != nullptr;
        rows.resize(output_rows);
        for (std::size_t y = 0; y < output_rows; ++y)
        {
            const auto virtual_y = start + y;
            if (virtual_y < history)
            {
                const auto line = screen_->history_line(virtual_y);
                rows[y].cells.assign(line.begin(), line.end());
                rows[y].state.flags = screen_->history_flags(virtual_y);
                rows[y].state.command_exit_code = screen_->history_command_exit_code(virtual_y).value_or(
                    screen::no_command_exit_code);
                rows[y].graphemes = screen_->history_graphemes(virtual_y);
            }
            else
            {
                const auto screen_y = virtual_y - history;
                if (screen_y < screen_->height())
                {
                    rows[y] = show_normal ? normal_->block(screen_y) : screen_->block(screen_y);
                }
            }
        }
    }

    std::size_t width{};
    std::size_t height{};
    std::vector<renderer_row> rows;
    std::vector<renderer_image> images;
    screen::cursor_state cursor;
    screen::selection_range selection_copy;
    std::u16string title;
    std::u16string composition_;
    bool focused_{};
    double scroll_pixels_{};
    float cell_width_{1.0f};
    float cell_height_{1.0f};
    bool scrollbar_hovered_{};
    float scroll_row_height_{1.0f};

  private:
    std::unique_ptr<screen::screen_buffer> screen_;
    std::unique_ptr<screen::screen_buffer> normal_;
    screen::console_state state_;
    bool alternate_active_{};
};

inline void capture_normal_buffer(renderer_view &view, const screen::screen_buffer &source)
{
    if (!source.alternate_active())
    {
        return;
    }
    auto &normal = view.normal_buffer();
    normal.styles() = source.styles();
    for (std::size_t y = 0; y < source.height(); ++y)
    {
        for (std::size_t x = 0; x < source.width(); ++x)
        {
            const auto &value = source.main_at(x, y);
            if (value.has_image())
            {
                (void)normal.write_image(x, y, value.image_fragment_id(), value.style(),
                                         static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                         value.flags());
                continue;
            }
            const auto cluster = source.main_cluster_of(y, value);
            if (!cluster.empty())
            {
                (void)normal.write_cluster(x, y, cluster, value.style(),
                                           static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                           value.flags());
            }
            else if (!value.is_blank())
            {
                (void)normal.write_scalar(x, y, value.primary(), value.style(),
                                          static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                          value.flags());
            }
            else
            {
                (void)normal.write_scalar(x, y, u' ', value.style(), screen::cell_width::narrow,
                                          value.hyperlink(), value.flags());
            }
        }
    }
}

[[nodiscard]] inline renderer_view capture_renderer_view(console &source)
{
    renderer_view view{source.buffer().width(), source.buffer().height()};
    view.set_alternate_active(source.buffer().alternate_active());
    view.buffer().resize(source.buffer().width(), source.buffer().height(), source.state().default_style, true);
    view.buffer().styles() = source.buffer().styles();
    capture_normal_buffer(view, source.buffer());
    view.buffer().set_history_limit(source.buffer().history_limit());
    for (std::size_t index = 0; index < source.buffer().history_size(); ++index)
    {
        view.buffer().append_history(source.buffer().copy_history_row(index));
    }

    view.rows.resize(view.height);
    for (std::size_t y = 0; y < view.height; ++y)
    {
        auto &row = view.rows[y];
        row.cells.resize(view.width);
        for (std::size_t x = 0; x < view.width; ++x)
        {
            const auto &value = source.buffer().at(x, y);
            auto &target = row.cells[x];
            target.value = value;
            const auto cluster = source.buffer().cluster_of(y, value);
            target.cluster.assign(cluster.begin(), cluster.end());
            if (!cluster.empty())
            {
                (void)view.buffer().write_cluster(x, y, cluster, value.style(), static_cast<screen::cell_width>(value.width()),
                                                  value.hyperlink(), value.flags());
            }
            else if (!value.is_blank())
            {
                (void)view.buffer().write_scalar(x, y, value.primary(), value.style(),
                                                 static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                 value.flags());
            }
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
    view.state().set_cursor(view.cursor.x, view.cursor.y);
    view.state().title = source.state().title;
    view.state().title_changed = source.state().title_changed;
    view.title = source.state().title;
    if (source.selection().active)
    {
        view.state().set_selection(source.selection().anchor_x, source.selection().anchor_y, source.selection().caret_x,
                                   source.selection().caret_y, source.selection().mode);
    }
    else
    {
        view.state().clear_selection();
    }
    view.composition_ = std::u16string{source.ime_composition()};
    view.focused_ = source.has_focus();
    view.scrollbar_hovered_ = source.scrollbar_hovered();
    view.scroll_pixels_ = source.scroll_pixels();
    view.scroll_row_height_ = source.scroll_row_height();
    view.cell_width_ = source.cell_width();
    view.cell_height_ = source.cell_height();
    return view;
}

[[nodiscard]] inline renderer_view capture_renderer_view(corehost::console::console_kernel &source,
                                                          std::u16string_view composition = {}, bool focused = false)
{
    renderer_view view{source.screen().width(), source.screen().height()};
    view.set_alternate_active(source.screen().alternate_active());
    view.buffer().resize(view.width, view.height, source.state().default_style, true);
    view.buffer().styles() = source.screen().styles();
    capture_normal_buffer(view, source.screen());
    view.buffer().set_history_limit(source.screen().history_limit());
    for (std::size_t index = 0; index < source.screen().history_size(); ++index)
    {
        view.buffer().append_history(source.screen().copy_history_row(index));
    }
    const auto &image_table = source.screen().images();
    view.images.reserve(image_table.size());
    view.images.push_back(renderer_image{});
    for (std::uint32_t id = 1; id < image_table.size(); ++id)
    {
        renderer_image image;
        image.fragment = image_table.at(id);
        image.generation = image_table.generation(id);
        if (const auto *pixels = image_table.pixels(id); pixels != nullptr)
        {
            image.pixels = *pixels;
        }
        const auto target_id = view.buffer().images().intern(image.fragment);
        if (target_id == id && image_table.pixels(id) != nullptr)
        {
            view.buffer().images().set_pixels(target_id, image.pixels);
        }
        view.images.push_back(std::move(image));
    }

    view.rows.resize(view.height);
    for (std::size_t y = 0; y < view.height; ++y)
    {
        auto &row = view.rows[y];
        row.cells.resize(view.width);
        for (std::size_t x = 0; x < view.width; ++x)
        {
            const auto &value = source.screen().at(x, y);
            auto &target = row.cells[x];
            target.value = value;
            if (value.has_image())
            {
                (void)view.buffer().write_image(x, y, value.image_fragment_id(), value.style(),
                                                static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                value.flags());
                continue;
            }
            const auto cluster = source.screen().cluster_of(y, value);
            target.cluster.assign(cluster.begin(), cluster.end());
            if (!cluster.empty())
            {
                (void)view.buffer().write_cluster(x, y, cluster, value.style(),
                                                  static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                  value.flags());
            }
            else if (!value.is_blank())
            {
                (void)view.buffer().write_scalar(x, y, value.primary(), value.style(),
                                                 static_cast<screen::cell_width>(value.width()), value.hyperlink(),
                                                 value.flags());
            }
        }
    }

    view.cursor = source.state().cursor();
    view.state().set_cursor(view.cursor.x, view.cursor.y);
    view.state().title = source.state().title;
    view.state().title_changed = source.state().title_changed;
    view.title = source.state().title;
    if (source.state().selection().active)
    {
        view.state().set_selection(source.state().selection().anchor_x, source.state().selection().anchor_y,
                                   source.state().selection().caret_x, source.state().selection().caret_y,
                                   source.state().selection().mode);
    }
    else
    {
        view.state().clear_selection();
    }
    view.composition_ = std::u16string{composition};
    view.focused_ = focused;
    return view;
}

} // namespace corehost::window