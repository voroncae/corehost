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

namespace corehost::window
{
// Owns viewport scroll offset and pending wheel/drag/row requests. Scrollbar
// animation and drawing live in renderer_scrollbar_state/renderer.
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
        scroll_requested_.store(true, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    void request_drag(int pixels) noexcept
    {
        pending_drag_.fetch_add(pixels, std::memory_order_relaxed);
        scroll_requested_.store(true, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    void request_rows(double rows) noexcept
    {
        pending_rows_.fetch_add(rows, std::memory_order_relaxed);
        scroll_requested_.store(true, std::memory_order_relaxed);
        wake_requested_.store(true, std::memory_order_relaxed);
    }

    void request_row(std::size_t history_row) noexcept
    {
        pending_row_.store(history_row, std::memory_order_relaxed);
        scroll_requested_.store(true, std::memory_order_relaxed);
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

    [[nodiscard]] renderer_scrollbar_state &scrollbar() noexcept
    {
        return scrollbar_;
    }

    [[nodiscard]] const renderer_scrollbar_state &scrollbar() const noexcept
    {
        return scrollbar_;
    }

    void set_arrow_pressed(int arrow) noexcept
    {
        arrow_pressed_.store(arrow, std::memory_order_relaxed);
    }

    [[nodiscard]] int arrow_pressed() const noexcept
    {
        return arrow_pressed_.load(std::memory_order_relaxed);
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
        apply_pending_requests(view, row_height);
        apply_pending_scroll(view, row_count, row_height);
        if (view.alternate_active())
        {
            view.set_scroll_pixels(0.0);
        }
        preserve_history_position(view, row_height);
        const auto history = view.history_size();
        update_bounds(view, row_height, history);
        const auto pixels = view.scroll_pixels();
        const bool requested = scroll_requested_.exchange(false, std::memory_order_relaxed);
        const auto changed = resized || first_update_ || std::abs(pixels - pixels_) > 0.01 ||
                             history != history_size_;
        if (!changed)
        {
            if (requested && pixels > 0.0)
            {
                // A clamped wheel request must still refresh the
                // history-composited rows; otherwise a stale/blank frame can
                // remain on screen at the top.
                const auto whole = static_cast<std::size_t>(pixels / row_height);
                const auto fraction_pixels = pixels - static_cast<double>(whole) * row_height;
                const bool extra = fraction_pixels > 0.01;
                rows.prepare_scrolled_rows(view, whole + (extra ? 1U : 0U), extra ? 1U : 0U);
                display_rows_ = rows.scroll_row_count();
                return true;
            }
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

    void apply_pending_requests(renderer_view &view, double row_height) noexcept
    {
        const auto target_row =
            pending_row_.exchange(std::numeric_limits<std::size_t>::max(), std::memory_order_relaxed);
        if (target_row != std::numeric_limits<std::size_t>::max())
        {
            const auto history_rows = view.history_size();
            const auto clamped = std::min(target_row, history_rows);
            view.set_scroll_pixels(static_cast<double>(clamped) * row_height);
            at_top_ = history_rows != 0 && clamped >= history_rows;
            at_bottom_ = clamped == 0;
        }

        const auto pending_rows = pending_rows_.exchange(0.0, std::memory_order_relaxed);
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

    void apply_pending_scroll(renderer_view &view, std::size_t row_count, double row_height) noexcept
    {
        const auto history_now = view.history_size();
        const auto wheel_delta = pending_wheel_.exchange(0, std::memory_order_relaxed);
        if (wheel_delta != 0)
        {
            apply_content_delta(view,
                                static_cast<double>(wheel_delta) / 120.0 * 3.0 * row_height);
        }
        const auto drag_delta = pending_drag_.exchange(0, std::memory_order_relaxed);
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
        current_row_.store(whole, std::memory_order_relaxed);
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
    std::atomic<std::size_t> current_row_{};
    std::atomic<std::size_t> pending_row_{std::numeric_limits<std::size_t>::max()};
    std::atomic<double> pending_rows_{};
    std::atomic<int> pending_wheel_{};
    std::atomic<int> pending_drag_{};
    std::atomic<int> arrow_pressed_{-1};
    std::atomic_bool scroll_requested_{};
    std::atomic_bool wake_requested_{};
    renderer_scrollbar_state scrollbar_;
    bool at_top_{};
    bool at_bottom_{true};
    bool first_update_{true};
};
} // namespace corehost::window
