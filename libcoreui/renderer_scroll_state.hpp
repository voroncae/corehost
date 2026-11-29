#pragma once

#include "console_theme.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_view.hpp"
#include "scrollbar.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>

namespace corehost::window
{
// Owns viewport scroll offset, pending wheel/drag/row requests and the
// scrollbar animation state. The worker only asks it to advance a frame or to
// read the small amount of layout information needed for presentation.
class renderer_scroll_state final
{
  public:
    void set_client_size(float width, float height) noexcept
    {
        client_width_ = width;
        client_height_ = height;
    }

    [[nodiscard]] float client_width() const noexcept
    {
        return client_width_;
    }

    [[nodiscard]] float client_height() const noexcept
    {
        return client_height_;
    }

    void request_wheel(int delta) noexcept
    {
        pending_wheel_.fetch_add(delta, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    void request_drag(int pixels) noexcept
    {
        pending_drag_.fetch_add(pixels, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    void request_rows(double rows) noexcept
    {
        pending_rows_.fetch_add(rows, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    void request_row(std::size_t history_row) noexcept
    {
        pending_row_.store(history_row, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    [[nodiscard]] std::size_t current_row() const noexcept
    {
        return current_row_.load(std::memory_order_relaxed);
    }

    [[nodiscard]] bool take_wake_request() noexcept
    {
        return wake_requested_.exchange(false, std::memory_order_relaxed);
    }

    void set_arrow_pressed(int arrow) noexcept
    {
        arrow_pressed_.store(arrow, std::memory_order_relaxed);
    }

    [[nodiscard]] int arrow_pressed() const noexcept
    {
        return arrow_pressed_.load(std::memory_order_relaxed);
    }

    void set_hovered(bool hovered) noexcept
    {
        scrollbar_hovered_ = hovered;
    }

    [[nodiscard]] bool hovered() const noexcept
    {
        return scrollbar_hovered_;
    }

    [[nodiscard]] bool animate_expand(bool reduce_motion, std::size_t frames) noexcept
    {
        const auto target = scrollbar_hovered_ ? 1.0f : 0.0f;
        if (reduce_motion)
        {
            scrollbar_expand_ = target;
            scrollbar_animation_active_ = false;
            return false;
        }
        if (scrollbar_expand_ == target)
        {
            scrollbar_animation_active_ = false;
            return false;
        }
        const auto step = 1.0f / static_cast<float>(frames);
        scrollbar_expand_ = target > scrollbar_expand_ ? std::min(target, scrollbar_expand_ + step)
                                                        : std::max(target, scrollbar_expand_ - step);
        scrollbar_animation_active_ = true;
        return true;
    }

    [[nodiscard]] bool scrollbar_animation_active() const noexcept
    {
        return scrollbar_animation_active_;
    }

    [[nodiscard]] float expand() const noexcept
    {
        return scrollbar_expand_;
    }

    [[nodiscard]] double fraction() const noexcept
    {
        return fraction_;
    }

    [[nodiscard]] double scroll_shift(float cell_height) const noexcept
    {
        return -fraction_ * static_cast<double>(cell_height);
    }

    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return history_size_;
    }

    [[nodiscard]] std::size_t display_rows() const noexcept
    {
        return display_rows_;
    }

    [[nodiscard]] double pixels() const noexcept
    {
        return pixels_;
    }

    [[nodiscard]] bool at_top() const noexcept
    {
        return at_top_;
    }

    [[nodiscard]] bool at_bottom() const noexcept
    {
        return at_bottom_;
    }

    [[nodiscard]] double view_top(double row_height) const noexcept
    {
        return static_cast<double>(history_size_) - pixels_ / row_height;
    }

    void mark_view_rows_dirty() noexcept
    {
        view_rows_dirty_ = true;
    }

    // Advances one renderer frame. Returns true when the viewport content
    // changed and the row cache was rebuilt from scrolled rows.
    bool update(renderer_view &view, renderer_row_cache &rows, std::size_t row_count, float cell_width,
                double row_height, bool resized) noexcept
    {
        view.set_scroll_row_height(static_cast<float>(row_height));
        view.set_cell_metrics(cell_width, static_cast<float>(row_height));
        if (view_pixels_ != 0.0)
        {
            view.set_scroll_pixels(view_pixels_);
        }

        const auto target_row = pending_row_.exchange(std::numeric_limits<std::size_t>::max(),
                                                      std::memory_order_relaxed);
        if (target_row != std::numeric_limits<std::size_t>::max())
        {
            const auto history_rows = view.history_size();
            const auto clamped = std::min(target_row, history_rows);
            view.set_scroll_pixels(static_cast<double>(clamped) * row_height);
            at_top_ = history_rows != 0 && clamped >= history_rows;
            at_bottom_ = clamped == 0;
        }

        const auto pending_rows = pending_rows_.exchange(0.0, std::memory_order_relaxed);
        if (pending_rows != 0.0)
        {
            if (!((pending_rows > 0.0 && at_top_) || (pending_rows < 0.0 && at_bottom_)))
            {
                view.scroll_by_pixels(pending_rows * row_height);
            }
            if (pending_rows < 0.0)
            {
                at_top_ = false;
            }
            else if (pending_rows > 0.0)
            {
                at_bottom_ = false;
            }
        }

        const auto history_now = view.history_size();
        const auto apply_content_delta = [&](double delta) {
            if (delta == 0.0 || (delta > 0.0 && at_top_) || (delta < 0.0 && at_bottom_))
            {
                return;
            }
            view.scroll_by_pixels(delta);
            if (delta < 0.0)
            {
                at_top_ = false;
            }
            else
            {
                at_bottom_ = false;
            }
        };
        const auto wheel_delta = pending_wheel_.exchange(0, std::memory_order_relaxed);
        if (wheel_delta != 0)
        {
            apply_content_delta(static_cast<double>(wheel_delta) / 120.0 * 3.0 * row_height);
        }
        const auto drag_delta = pending_drag_.exchange(0, std::memory_order_relaxed);
        if (drag_delta != 0 && history_now != 0)
        {
            const auto client_height = client_height_ > 0.0f ? static_cast<double>(client_height_)
                                                             : static_cast<double>(row_count) * row_height;
            const auto track_height = std::max(1.0, client_height - 48.0);
            const auto thumb_height = std::clamp(track_height * static_cast<double>(row_count) /
                                                     static_cast<double>(history_now + row_count),
                                                 std::min(24.0, track_height), track_height);
            const auto travel = std::max(1.0, track_height - thumb_height);
            const auto max_scroll = static_cast<double>(history_now) * row_height;
            apply_content_delta(static_cast<double>(drag_delta) * max_scroll / travel);
        }

        if (view.alternate_active())
        {
            view.set_scroll_pixels(0.0);
        }
        view_pixels_ = view.scroll_pixels();
        const auto history = view.history_size();
        auto pixels = view.scroll_pixels();
        if (pixels > 0.0 && history > history_size_)
        {
            // Keep the viewed history row fixed when new output is appended.
            view.scroll_by_pixels(static_cast<double>(history - history_size_) * row_height);
            pixels = view.scroll_pixels();
            view_pixels_ = pixels;
        }

        const auto max_scroll = static_cast<double>(history) * row_height;
        if (history == 0)
        {
            at_top_ = false;
            at_bottom_ = true;
        }
        else
        {
            if (!at_top_)
            {
                at_top_ = pixels >= max_scroll - 0.5;
            }
            if (!at_bottom_)
            {
                at_bottom_ = pixels <= 0.5;
            }
        }

        const auto changed = resized || view_rows_dirty_ || std::abs(pixels - pixels_) > 0.01 ||
                             history != history_size_;
        if (!changed)
        {
            return false;
        }

        const auto whole = static_cast<std::size_t>(pixels / row_height);
        const auto fraction_pixels = pixels - static_cast<double>(whole) * row_height;
        const bool extra = fraction_pixels > 0.01;
        rows.prepare_scrolled_rows(view, whole + (extra ? 1U : 0U), extra ? 1U : 0U);
        pixels_ = pixels;
        current_row_.store(whole, std::memory_order_relaxed);
        fraction_ = extra ? 1.0 - fraction_pixels / row_height : 0.0;
        view_rows_dirty_ = false;
        history_size_ = history;
        display_rows_ = rows.scroll_row_count();
        return true;
    }

    void append_scrollbar(renderer_quad_cache &quads, renderer_glyph_cache &glyphs,
                          const console_palette &palette, bool alternate, std::size_t columns, std::size_t rows,
                          float cell_width, float cell_height, unsigned dpi, float atlas_scale)
    {
        if (history_size_ == 0 || alternate)
        {
            return;
        }
        const auto sample = 0.5f / static_cast<float>(glyphs.atlas_size());
        const auto scale = static_cast<float>(dpi) / 96.0f;
        const auto scrollbar_width = scrollbar::default_width * scale;
        const auto width = client_width_ > 0.0f ? client_width_ : static_cast<float>(columns) * cell_width;
        const auto height = client_height_ > 0.0f ? client_height_ : static_cast<float>(rows) * cell_height;
        const auto top = std::max(0.0, view_top(static_cast<double>(cell_height)));
        const scrollbar::state state{history_size_ + rows, rows, top};
        const auto geometry =
            scrollbar::compute(width - scrollbar_width, 0.0f, scrollbar_width, height, state,
                               scrollbar::track_inset * scale);
        if (!geometry.visible)
        {
            return;
        }

        const auto expand = this->expand();
        const console_color thumb_color{255, 255, 255};
        const auto thumb_width =
            (scrollbar::thin_thumb_width + (scrollbar::expanded_thumb_width - scrollbar::thin_thumb_width) * expand) *
            scale;
        const auto thumb_x = width - scrollbar::thumb_right_margin * scale - thumb_width;
        if (expand > 0.0f)
        {
            quads.add_text_line(width - scrollbar_width, 0.0f, scrollbar_width, height, thumb_color, sample,
                                scrollbar::track_alpha * expand);
        }
        static const auto thumb_mask = quad_utils::make_thumb_mask();
        const auto *thumb_region = glyphs.find_mask(scrollbar::thumb_mask_key, scrollbar::mask_size,
                                                    scrollbar::mask_size, thumb_mask);
        if (thumb_region == nullptr)
        {
            quads.add_text_line(thumb_x, geometry.thumb_y, thumb_width, geometry.thumb_height, thumb_color, sample,
                                scrollbar::thumb_alpha);
        }
        else
        {
            const auto cap = std::min(scrollbar::expanded_thumb_width * scrollbar::thumb_cap_ratio * scale,
                                      geometry.thumb_height * 0.5f);
            const auto u0 = static_cast<float>(thumb_region->x) * atlas_scale;
            const auto u1 = static_cast<float>(thumb_region->x + scrollbar::mask_size) * atlas_scale;
            const auto v0 = static_cast<float>(thumb_region->y) * atlas_scale;
            const auto v1 = static_cast<float>(thumb_region->y + scrollbar::mask_size) * atlas_scale;
            const auto vm = static_cast<float>(thumb_region->y + scrollbar::mask_size / 2) * atlas_scale;
            quads.add_text_mask(thumb_x, geometry.thumb_y, thumb_width, cap, u0, v0, u1, vm, thumb_color,
                                scrollbar::thumb_alpha);
            quads.add_text_mask(thumb_x, geometry.thumb_y + cap, thumb_width,
                                std::max(0.0f, geometry.thumb_height - cap * 2.0f), u0, vm, u1, vm, thumb_color,
                                scrollbar::thumb_alpha);
            quads.add_text_mask(thumb_x, geometry.thumb_y + geometry.thumb_height - cap, thumb_width, cap, u0, vm,
                                u1, v1, thumb_color, scrollbar::thumb_alpha);
        }

        if (expand > 0.01f)
        {
            static const auto up_mask = quad_utils::make_arrow_mask(false);
            static const auto down_mask = quad_utils::make_arrow_mask(true);
            const auto arrow_center = width - scrollbar::arrow_center_from_right * scale;
            const auto arrow_width = scrollbar::arrow_visual_width * scale;
            const auto arrow_height = scrollbar::arrow_visual_height * scale;
            const auto arrow_margin = scrollbar::arrow_visual_margin * scale;
            const auto background = palette.default_background;
            const bool dark_theme =
                (static_cast<unsigned>(background.r) + background.g + background.b) / 3 < 128;
            const console_color arrow_color =
                dark_theme ? console_color{255, 255, 255} : palette.default_foreground;
            const console_color pressed_arrow_color =
                dark_theme ? console_color{0x63, 0x63, 0x63}
                           : blend_color(arrow_color, console_color{255, 255, 255}, 0.5f);
            const auto *up = glyphs.find_mask(scrollbar::arrow_up_mask_key, scrollbar::mask_size,
                                              scrollbar::mask_size, up_mask);
            const auto *down = glyphs.find_mask(scrollbar::arrow_down_mask_key, scrollbar::mask_size,
                                                scrollbar::mask_size, down_mask);
            for (int i = 0; i < 2; ++i)
            {
                const auto *region = i == 0 ? up : down;
                if (region == nullptr)
                {
                    continue;
                }
                const bool pressed = arrow_pressed() == i;
                const auto pressed_scale = pressed ? 0.8f : 1.0f;
                const auto draw_width = arrow_width * pressed_scale;
                const auto draw_height = arrow_height * pressed_scale;
                const auto u0 = static_cast<float>(region->x) * atlas_scale;
                const auto v0 = static_cast<float>(region->y) * atlas_scale;
                const auto base_y =
                    i == 0 ? arrow_margin : height - arrow_margin - arrow_height;
                const auto draw_y = base_y + (arrow_height - draw_height) * 0.5f;
                const auto color = pressed ? pressed_arrow_color : arrow_color;
                quads.add_text_mask(std::round(arrow_center - draw_width * 0.5f), std::round(draw_y), draw_width,
                                    draw_height, u0, v0,
                                    static_cast<float>(region->x + scrollbar::mask_size) * atlas_scale,
                                    static_cast<float>(region->y + scrollbar::mask_size) * atlas_scale, color,
                                    pressed ? 1.0f : scrollbar::thumb_alpha * expand);
            }
        }
    }

  private:
    float client_width_{};
    float client_height_{};
    double pixels_{};
    double fraction_{};
    double view_pixels_{};
    std::size_t history_size_{};
    std::size_t display_rows_{};
    std::atomic<std::size_t> current_row_{};
    std::atomic<std::size_t> pending_row_{std::numeric_limits<std::size_t>::max()};
    std::atomic<double> pending_rows_{};
    std::atomic<int> pending_wheel_{};
    std::atomic<int> pending_drag_{};
    std::atomic<int> arrow_pressed_{-1};
    std::atomic_bool wake_requested_{};
    bool scrollbar_hovered_{};
    bool scrollbar_animation_active_{};
    float scrollbar_expand_{};
    bool at_top_{};
    bool at_bottom_{true};
    bool view_rows_dirty_{true};
};
} // namespace corehost::window
