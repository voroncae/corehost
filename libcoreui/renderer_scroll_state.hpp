#pragma once

#include "renderer_row_cache.hpp"
#include "renderer_scrollbar_state.hpp"
#include "renderer_view.hpp"
#include "scrollbar.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstddef>
#include <limits>
#include <mutex>

namespace corehost::window
{
// Owns viewport scroll offset and pending wheel/drag/row requests. Scrollbar
// animation and drawing live in renderer_scrollbar_state/renderer.
class renderer_scroll_state final
{
  public:
    struct requests final
    {
        int wheel{};
        int drag{};
        double rows{};
        std::size_t row{std::numeric_limits<std::size_t>::max()};
    };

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

    void request_wheel(int delta)
    {
        std::lock_guard lock{request_mutex_};
        pending_.wheel += delta;
        wake_requested_.store(true, std::memory_order_release);
    }

    void request_drag(int pixels)
    {
        std::lock_guard lock{request_mutex_};
        pending_.drag += pixels;
        wake_requested_.store(true, std::memory_order_release);
    }

    void request_rows(double rows)
    {
        std::lock_guard lock{request_mutex_};
        pending_.rows += rows;
        wake_requested_.store(true, std::memory_order_release);
    }

    void request_row(std::size_t history_row)
    {
        std::lock_guard lock{request_mutex_};
        pending_.row = history_row;
        wake_requested_.store(true, std::memory_order_release);
    }

    [[nodiscard]] requests take_requests()
    {
        std::lock_guard lock{request_mutex_};
        auto result = pending_;
        pending_ = {};
        return result;
    }

    [[nodiscard]] std::size_t current_row() const
    {
        std::lock_guard lock{request_mutex_};
        return current_row_;
    }

    [[nodiscard]] bool take_wake_request() noexcept
    {
        return wake_requested_.exchange(false, std::memory_order_acquire);
    }

    [[nodiscard]] renderer_scrollbar_state &scrollbar() noexcept
    {
        return scrollbar_;
    }

    [[nodiscard]] const renderer_scrollbar_state &scrollbar() const noexcept
    {
        return scrollbar_;
    }

    void set_arrow_pressed(int arrow)
    {
        std::lock_guard lock{request_mutex_};
        arrow_pressed_ = arrow;
    }

    [[nodiscard]] int arrow_pressed() const
    {
        std::lock_guard lock{request_mutex_};
        return arrow_pressed_;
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

    // Advances one renderer frame. Returns true when the viewport content
    // changed and the row cache was rebuilt from scrolled rows.
    bool update(renderer_view &view, renderer_row_cache &rows, std::size_t row_count, float cell_width,
                double row_height, bool resized) noexcept
    {
        prepare_view(view, cell_width, row_height);
        const auto requests = take_requests();
        apply_pending_requests(view, requests, row_height);
        apply_pending_scroll(view, requests, row_count, row_height);
        if (view.alternate_active())
        {
            view.set_scroll_pixels(0.0);
        }
        preserve_history_position(view, row_height);
        const auto history = view.history_size();
        update_bounds(view, row_height, history);
        const auto pixels = view.scroll_pixels();
        const auto changed = resized || first_update_ || std::abs(pixels - pixels_) > 0.01 ||
                             history != history_size_;
        if (!changed)
        {
            return false;
        }
        rebuild_scroll_rows(view, rows, row_height, history);
        return true;
    }

    [[nodiscard]] scrollbar::state scrollbar_state(std::size_t visible_rows, double row_height) const noexcept
    {
        return {history_size_ + visible_rows, visible_rows, std::max(0.0, view_top(row_height))};
    }

  private:
    void prepare_view(renderer_view &view, float cell_width, double row_height) noexcept
    {
        view.set_scroll_row_height(static_cast<float>(row_height));
        view.set_cell_metrics(cell_width, static_cast<float>(row_height));
        if (view_pixels_ != 0.0)
        {
            view.set_scroll_pixels(view_pixels_);
        }
    }

    void apply_pending_requests(renderer_view &view, const requests &pending, double row_height) noexcept
    {
        const auto target_row = pending.row;
        if (target_row != std::numeric_limits<std::size_t>::max())
        {
            const auto history_rows = view.history_size();
            const auto clamped = std::min(target_row, history_rows);
            view.set_scroll_pixels(static_cast<double>(clamped) * row_height);
            at_top_ = history_rows != 0 && clamped >= history_rows;
            at_bottom_ = clamped == 0;
        }

        const auto pending_rows = pending.rows;
        if (pending_rows == 0.0)
        {
            return;
        }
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

    void apply_content_delta(renderer_view &view, double delta) noexcept
    {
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
    }

    void apply_pending_scroll(renderer_view &view, const requests &pending, std::size_t row_count,
                              double row_height) noexcept
    {
        const auto history_now = view.history_size();
        const auto wheel_delta = pending.wheel;
        if (wheel_delta != 0)
        {
            apply_content_delta(view,
                                static_cast<double>(wheel_delta) / 120.0 * 3.0 * row_height);
        }
        const auto drag_delta = pending.drag;
        if (drag_delta == 0 || history_now == 0)
        {
            return;
        }
        const auto client_height = client_height_ > 0.0f ? static_cast<double>(client_height_)
                                                         : static_cast<double>(row_count) * row_height;
        const auto track_height = std::max(1.0, client_height - 48.0);
        const auto thumb_height = std::clamp(track_height * static_cast<double>(row_count) /
                                                 static_cast<double>(history_now + row_count),
                                             std::min(24.0, track_height), track_height);
        const auto travel = std::max(1.0, track_height - thumb_height);
        const auto max_scroll = static_cast<double>(history_now) * row_height;
        apply_content_delta(view, static_cast<double>(drag_delta) * max_scroll / travel);
    }

    void preserve_history_position(renderer_view &view, double row_height) noexcept
    {
        view_pixels_ = view.scroll_pixels();
        const auto history = view.history_size();
        auto pixels = view.scroll_pixels();
        if (pixels > 0.0 && history > history_size_)
        {
            // Keep the viewed history row fixed when new output is appended.
            view.scroll_by_pixels(static_cast<double>(history - history_size_) * row_height);
            view_pixels_ = view.scroll_pixels();
        }
    }

    void update_bounds(renderer_view &view, double row_height, std::size_t history) noexcept
    {
        const auto pixels = view.scroll_pixels();
        const auto max_scroll = static_cast<double>(history) * row_height;
        if (history == 0)
        {
            at_top_ = false;
            at_bottom_ = true;
            return;
        }
        if (!at_top_)
        {
            at_top_ = pixels >= max_scroll - 0.5;
        }
        if (!at_bottom_)
        {
            at_bottom_ = pixels <= 0.5;
        }
    }

    void rebuild_scroll_rows(renderer_view &view, renderer_row_cache &rows, double row_height,
                             std::size_t history) noexcept
    {
        const auto pixels = view.scroll_pixels();
        const auto whole = static_cast<std::size_t>(pixels / row_height);
        const auto fraction_pixels = pixels - static_cast<double>(whole) * row_height;
        const bool extra = fraction_pixels > 0.01;
        rows.prepare_scrolled_rows(view, whole + (extra ? 1U : 0U), extra ? 1U : 0U);
        pixels_ = pixels;
        {
            std::lock_guard lock{request_mutex_};
            current_row_ = whole;
        }
        fraction_ = extra ? 1.0 - fraction_pixels / row_height : 0.0;
        first_update_ = false;
        history_size_ = history;
        display_rows_ = rows.scroll_row_count();
    }

    float client_width_{};
    float client_height_{};
    double pixels_{};
    double fraction_{};
    double view_pixels_{};
    std::size_t history_size_{};
    std::size_t display_rows_{};
    mutable std::mutex request_mutex_;
    requests pending_;
    std::size_t current_row_{};
    int arrow_pressed_{-1};
    std::atomic_bool wake_requested_{};
    renderer_scrollbar_state scrollbar_;
    bool at_top_{};
    bool at_bottom_{true};
    bool first_update_{true};
};
} // namespace corehost::window
