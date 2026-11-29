#pragma once

#include "cell_atlas.hpp"
#include "utility/abi_string.hpp"
#include "utility/log.hpp"
#include "utility/raw_buffer.hpp"
#include "color_cell_atlas.hpp"
#include "config.hpp"
#include "renderer_view.hpp"
#include "renderer_view_source.hpp"
#include "renderer_row_applier.hpp"
#include "renderer_row_cache.hpp"
#include "renderer_row_quad_cache.hpp"
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_config.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_grid_painter.hpp"
#include "renderer_thread_host.hpp"
#include "renderer_scroll_state.hpp"
#include "renderer_scrollbar_renderer.hpp"
#include "renderer_overlay_quads.hpp"
#include "renderer_presenter.hpp"
#include "renderer_atlas_submit.hpp"
#include "renderer_device_recovery.hpp"
#include "renderer_wait_timeout.hpp"
#include "renderer_snapshot_state.hpp"
#include "console_config.hpp"
#include "console_theme.hpp"
#include "scrollbar.hpp"
#include "d3d12_window_renderer.hpp"
#include "text_engine.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/srwlock.hpp"
#include <cstdint>
#include "win32/thread.hpp"

#include <Windows.h>

#include <algorithm>
#include <cassert>
#include <functional>
#include <limits>
#include <array>
#include <flat_map>
#include <flat_set>
#include <atomic>
#include <mutex>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace corehost::window
{
using namespace quad_utils;
using namespace renderer_config;

// Owns the renderer, text engine and atlas. It samples console damage on
// compositor clock ticks and presents only when something changed.
class renderer_view_worker final
{
  public:
    renderer_view_worker(const corehost_config &config,
                  std::u16string_view default_title = u"corehost")
        : config_{config}, scheme_{select_scheme(config.color, true)},
          fallback_families_{make_fallback_families(config.font)},
          text_{std::span<const uitext::font_fallback_entry>{fallback_families_}.first(make_fallback_count(config.font)),
                config.font.size, config.font.ligatures, config.font.variation, config.font.variation_bold,
                config.font.variation_italic, config.font.variation_bold_italic, config.font.anti_alias,
                config.font.rendering_mode},
          grid_painter_{config_, scheme_, snapshot_, row_cache_, glyphs_, scroll_, presenter_}
    {
    }

    ~renderer_view_worker()
    {
        stop();
    }

    renderer_view_worker(const renderer_view_worker &) = delete;
    renderer_view_worker &operator=(const renderer_view_worker &) = delete;

    using text_changed_callback = void (*)(void *);
    void set_text_changed_callback(text_changed_callback callback, void *data) noexcept
    {
        text_changed_callback_ = callback;
        text_changed_callback_data_ = data;
    }

    void set_transparent_background(bool transparent) noexcept
    {
        presenter_.set_transparent(transparent);
    }

    void set_scrollbar_arrow_pressed(int arrow) noexcept
    {
        scroll_.set_arrow_pressed(arrow);
        request_redraw();
    }

    void scroll_by_wheel(int delta) noexcept
    {
        scroll_.request_wheel(delta);
        thread_host_.wake();
    }

    void scroll_by_drag_pixels(int pixels) noexcept
    {
        scroll_.request_drag(pixels);
        thread_host_.wake();
    }

    void scroll_by_rows(double rows) noexcept
    {
        scroll_.request_rows(rows);
        thread_host_.wake();
    }

    void set_scroll_row(std::size_t history_row) noexcept
    {
        scroll_.request_row(history_row);
        thread_host_.wake();
    }

    void request_redraw() noexcept
    {
        redraw_requested_.store(true, std::memory_order_relaxed);
        thread_host_.wake();
    }

    void request_atlas_upload() noexcept
    {
        atlas_upload_requested_.store(true, std::memory_order_relaxed);
        thread_host_.wake();
    }



    void set_view_provider(renderer_snapshot_state::view_provider provider, void *context) noexcept
    {
        snapshot_.set_provider(provider, context);
    }

    struct grid_dimensions final
    {
        std::size_t columns{};
        std::size_t rows{};
    };

    [[nodiscard]] grid_dimensions grid_size() const noexcept
    {
        const auto packed = grid_size_.load(std::memory_order_relaxed);
        return {static_cast<std::size_t>(packed >> 32), static_cast<std::size_t>(packed & 0xFFFFFFFFu)};
    }

    [[nodiscard]] std::size_t grid_columns() const noexcept
    {
        return grid_size().columns;
    }

    [[nodiscard]] std::size_t grid_rows() const noexcept
    {
        return grid_size().rows;
    }

    [[nodiscard]] win32::handle_view grid_event() noexcept
    {
        return thread_host_.grid_view();
    }

    [[nodiscard]] std::size_t scroll_row() const noexcept
    {
        return scroll_.current_row();
    }

    struct scroll_snapshot final
    {
        std::size_t row{};
        std::size_t history{};
    };

    [[nodiscard]] scroll_snapshot presented_scroll() const noexcept
    {
        // Pack history and row into one atomic value so readers cannot
        // observe a half-updated scroll snapshot.
        const auto packed = presented_scroll_.load(std::memory_order_acquire);
        return {.row = static_cast<std::size_t>(packed & 0xffffffffU),
                .history = static_cast<std::size_t>(packed >> 32U)};
    }

    void submit(renderer_view &&view)
    {
        snapshot_.submit(std::move(view));
    }

    void start(HWND window)
    {
        assert(window != nullptr);
        window_ = window;
        thread_host_.start(&renderer_view_worker::thread_entry, this);
    }

    void stop()
    {
        thread_host_.stop();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        auto *worker = static_cast<renderer_view_worker *>(self);
        try
        {
            worker->run();
        }
        catch (const winrt::hresult_error &error)
        {
            LOG2("renderer_view_worker hresult=%08x message=%ls", static_cast<unsigned>(error.code()),
                 error.message().c_str());
        }
        catch (const std::exception &error)
        {
            LOG2("renderer_view_worker failed: %s", error.what());
        }
        catch (...)
        {
            LOG2("renderer_view_worker failed: unknown exception");
        }
        return 0;
    }

    void build_content_quads(bool force_full)
    {
        const auto grid = grid_size();
        const renderer_grid_painter::frame frame{
            .columns = grid.columns,
            .rows = grid.rows,
            .hovered_hyperlink = hovered_hyperlink_,
            .composition = {composition_.data(), composition_.size()},
            .composition_x = composition_x_,
            .composition_y = composition_y_,
            .text_blink_on = text_blink_on_,
            .metrics = frame_metrics_,
        };
        const bool previous_blinking = has_blinking_text_;
        const bool rebuild_all = force_full || row_quads_.size() != grid.rows;
        if (rebuild_all)
        {
            row_quads_.reset(grid.rows);
        }
        grid_painter_.begin_frame(frame, rebuild_all);
        bool any_blinking = false;
        if (rebuild_all)
        {
            for (std::size_t y = 0; y < grid.rows; ++y)
            {
                auto &row = row_quads_.prepare(y);
                any_blinking |= grid_painter_.paint_row(row, y);
            }
        }
        else
        {
            for (const auto y : row_cache_.dirty_rows())
            {
                if (y < grid.rows)
                {
                    any_blinking |= grid_painter_.paint_row(row_quads_.prepare(y), y);
                }
            }
        }
        row_quads_.compose(content_quads_);
        LOG2("content quads full=%d rows=%zu rowquads=%zu dirty=%zu dirtyfull=%d changed=%d content=%zu view0=%04x",
             rebuild_all ? 1 : 0, grid.rows, row_quads_.size(), row_cache_.dirty_rows().size(),
             row_cache_.dirty_full() ? 1 : 0, frame_changed_ ? 1 : 0, content_quads_.text_count(),
             snapshot_.primary_at(0, 0));
        has_blinking_text_ = rebuild_all ? any_blinking : (previous_blinking || any_blinking);
        row_cache_.clear_dirty_rows();
    }

    void build_cursor_quads()
    {
        cursor_quads_.begin_frame();
        if (!draw_cursor_)
        {
            return;
        }
        const auto grid = grid_size();
        overlay::append_cursor_quad(cursor_quads_, cursor_, config_.cursor, row_cache_.cells(), row_cache_.styles(),
                                    grid.columns, grid.rows, frame_metrics_.advance,
                                    frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap, scheme_,
                                    palette(), static_cast<float>(glyphs_.atlas_size()));
    }

    void build_scrollbar_quads()
    {
        const auto grid = grid_size();
        const auto cell_height =
            frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap;
        scrollbar_quads_.begin_frame();
        renderer_scrollbar::append(
            scrollbar_quads_, glyphs_, palette(), snapshot_.alternate_active(),
            scroll_.scrollbar_state(grid.rows, cell_height), scroll_.client_width(), scroll_.client_height(),
            grid.columns, grid.rows, frame_metrics_.advance, cell_height, dpi_,
            1.0f / static_cast<float>(glyphs_.atlas_size()), scroll_.scrollbar(), scroll_.arrow_pressed());
    }

    void compose_quads()
    {
        quads_.begin_frame();
        quads_.append(content_quads_);
        quads_.append(cursor_quads_);
        quads_.append(scrollbar_quads_);
    }

    DWORD wait_timeout() const noexcept
    {
        return renderer_wait::blink_timeout(config_, has_blinking_text_, focused_, cursor_, selection_, composition_,
                                            scroll_.pixels());
    }

    bool wait_for_next_frame(DWORD timeout)
    {
        if (scroll_.scrollbar().animation_active())
        {
            // Let the compositor pace animation at the display refresh rate.
            HANDLE waits[] = {thread_host_.stop_event().get(), thread_host_.wake_event().get(),
                              snapshot_.ready_event().get()};
            const auto result = ::DCompositionWaitForCompositorClock(3, waits, INFINITE);
            if (result == WAIT_FAILED)
            {
                win32::throw_last_error();
            }
            return result == WAIT_OBJECT_0;
        }

        const auto wait =
            win32::wait_any(thread_host_.stop_event(), thread_host_.wake_event(), snapshot_.ready_event(), timeout);
        return wait.abandoned() || (wait.signaled() && wait.index == 0);
    }

    void include_dirty_rect(LONG left, LONG top, LONG right, LONG bottom)
    {
        left = std::clamp<LONG>(left, 0, static_cast<LONG>(frame_width_));
        top = std::clamp<LONG>(top, 0, static_cast<LONG>(frame_height_));
        right = std::clamp<LONG>(right, 0, static_cast<LONG>(frame_width_));
        bottom = std::clamp<LONG>(bottom, 0, static_cast<LONG>(frame_height_));
        if (left >= right || top >= bottom)
        {
            return;
        }
        if (!frame_dirty_valid_)
        {
            frame_dirty_ = RECT{left, top, right, bottom};
            frame_dirty_valid_ = true;
            return;
        }
        frame_dirty_.left = std::min(frame_dirty_.left, left);
        frame_dirty_.top = std::min(frame_dirty_.top, top);
        frame_dirty_.right = std::max(frame_dirty_.right, right);
        frame_dirty_.bottom = std::max(frame_dirty_.bottom, bottom);
    }

    void scan_dirty_row(std::size_t y)
    {
        if (y >= row_cache_.update_count() || y >= frame_rows_)
            return;
        const auto &row = row_cache_.update_row(y);
        if (row.cells.empty())
            return;
        for (std::size_t x = 0; x < frame_columns_; ++x)
        {
            if (row.cells[x] != row_cache_.cell_at(x, y, frame_columns_))
            {
                include_dirty_rect(0,
                                   static_cast<LONG>(std::floor(static_cast<float>(y) *
                                                                 static_cast<float>(frame_row_height_))),
                                   static_cast<LONG>(frame_width_),
                                   static_cast<LONG>(std::ceil(static_cast<float>(y + 1) *
                                                                 static_cast<float>(frame_row_height_))));
                return;
            }
        }
    }

    void include_cursor_extent(const screen::cursor_state &value)
    {
        if (!value.visible || value.x >= frame_columns_ || value.y >= frame_rows_)
            return;
        include_dirty_rect(static_cast<LONG>(std::floor(static_cast<float>(value.x) * frame_metrics_.advance)),
                           static_cast<LONG>(std::floor(static_cast<float>(value.y) *
                                                         static_cast<float>(frame_row_height_))),
                           static_cast<LONG>(std::ceil(static_cast<float>(value.x + 1) * frame_metrics_.advance)),
                           static_cast<LONG>(std::ceil(static_cast<float>(value.y + 1) *
                                                         static_cast<float>(frame_row_height_))));
    }

    void compute_dirty_rect()
    {
        frame_dirty_valid_ = false;
        if (scroll_.pixels() > 0.0)
        {
            // Scrolled frames can switch between full content and small cursor
            // updates. Presenting a partial dirty rect can expose the cleared
            // backbuffer, so keep the whole client dirty until back at bottom.
            include_dirty_rect(0, 0, static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
            return;
        }
        const bool content_full_dirty = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                        frame_selection_changed_ || frame_focus_changed_ ||
                                        frame_text_blink_changed_ || frame_redraw_requested_;
        const bool cursor_dirty = frame_cursor_changed_ || frame_blink_changed_;
        const bool scrollbar_dirty = frame_scrollbar_visual_changed_;
        if (content_full_dirty)
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
        }
        else if (frame_changed_ && !frame_scroll_changed_)
        {
            row_cache_.visit_dirty_rows(frame_rows_,
                                        std::bind_front(&renderer_view_worker::scan_dirty_row, this));
        }
        if (cursor_dirty)
        {
            include_cursor_extent(cursor_);
            include_cursor_extent(frame_cursor_);
        }
        if (scrollbar_dirty && !content_full_dirty)
        {
            const auto scale = static_cast<float>(dpi_) / 96.0f;
            const auto bar_width = static_cast<LONG>(std::ceil(scrollbar::default_width * scale));
            include_dirty_rect(std::max<LONG>(0, static_cast<LONG>(frame_width_) - bar_width), 0,
                               static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
        }
        if (!frame_dirty_valid_)
        {
            include_dirty_rect(0, 0, static_cast<LONG>(frame_width_), static_cast<LONG>(frame_height_));
        }
    }

    bool update_scroll_view(renderer_view &view)
    {
        return scroll_.update(view, row_cache_, frame_rows_, frame_metrics_.advance, frame_row_height_, frame_resized_);
    }

    bool prepare_row_updates(renderer_view &view)
    {
        return row_cache_.prepare_updates(view) != 0;
    }

    void sample_frame(bool cursor_dirty, bool force_full_redraw)
    {
        if (!presenter_.sample_client_size(window_, frame_width_, frame_height_))
        {
            win32::throw_last_error();
        }
        const auto dpi = ::GetDpiForWindow(window_);
        frame_dpi_changed_ = dpi != 0 && dpi != dpi_;
        if (frame_dpi_changed_)
        {
            dpi_ = dpi;
            text_.set_size(config_.font.size * static_cast<float>(dpi_) / 96.0f);
            glyphs_.reset();
            cursor_dirty = true;
        }
        frame_metrics_ = text_.metrics();
        frame_row_height_ = static_cast<double>(frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap);

        const auto previous = force_full_redraw ? grid_dimensions{} : grid_size();
        frame_columns_ = previous.columns;
        frame_rows_ = previous.rows;
        const auto scrollbar_width = scrollbar::default_width * static_cast<float>(dpi) / 96.0f;
        const auto content_width = std::max(1.0f, static_cast<float>(frame_width_) - scrollbar_width);
        const auto desired_columns =
            std::max<std::size_t>(1, static_cast<std::size_t>(content_width / frame_metrics_.advance));
        const auto desired_rows = std::max<std::size_t>(
            1, static_cast<std::size_t>(static_cast<float>(frame_height_) /
                                        (frame_metrics_.ascent + frame_metrics_.descent + frame_metrics_.line_gap)));

        frame_resized_ = false;
        if (force_full_redraw || desired_columns != frame_columns_ || desired_rows != frame_rows_)
        {
            LOG2("console resize old=%zux%zu new=%zux%zu", frame_columns_, frame_rows_, desired_columns, desired_rows);
            snapshot_.resize(desired_columns, desired_rows);
            frame_columns_ = desired_columns;
            frame_rows_ = desired_rows;
            assert(desired_columns <= 0xFFFFFFFFu && desired_rows <= 0xFFFFFFFFu);
            grid_size_.store((static_cast<std::uint64_t>(desired_columns) << 32) |
                                 static_cast<std::uint64_t>(desired_rows),
                             std::memory_order_relaxed);
            thread_host_.notify_grid();
            row_cache_.reset(frame_columns_, frame_rows_);
            frame_resized_ = true;
        }

        frame_scroll_changed_ =
            snapshot_.with_view(std::bind_front(&renderer_view_worker::update_scroll_view, this));
        if (!frame_scroll_changed_)
        {
            // While scrolled, row_cache contains history-composited rows. Live
            // viewport updates would overwrite those rows and make the content
            // jump back to the bottom.
            frame_changed_ = scroll_.pixels() > 0.0
                                 ? false
                                 : snapshot_.with_view(
                                       std::bind_front(&renderer_view_worker::prepare_row_updates, this));
        }
        else
        {
            frame_changed_ = true;
        }

        frame_cursor_ = snapshot_.cursor();
        frame_selection_ = snapshot_.selection();
        frame_composition_ = snapshot_.ime_composition();
        frame_composition_x_ = frame_cursor_.x;
        frame_composition_y_ = frame_cursor_.y;
        frame_focused_ = snapshot_.has_focus();
        frame_scrollbar_hovered_ = snapshot_.scrollbar_hovered();
        if (config_.bell.mode != bell_mode_full::none && snapshot_.bell_count() != bell_count_)
        {
            bell_count_ = snapshot_.bell_count();
            (void)::PostMessageW(window_, WM_APP + 0x102, 0, 0);
        }
        if (!snapshot_.alternate_active() && !snapshot_.title().empty())
        {
            const std::u16string_view shell_title = snapshot_.title();
            if (std::u16string_view{fallback_title_.data(), fallback_title_.size()} != shell_title)
            {
                fallback_title_.assign(shell_title.begin(), shell_title.end());
            }
        }
        frame_title_changed_ = snapshot_.take_title_changed();
        if (frame_title_changed_)
        {
            frame_window_title_.assign(snapshot_.title().begin(), snapshot_.title().end());
            if (frame_window_title_.empty())
            {
                frame_window_title_.assign(fallback_title_.begin(), fallback_title_.end());
            }
            LOG2("window title changed len=%zu", frame_window_title_.size());
        }

        frame_cursor_changed_ = cursor_dirty || !same_cursor(cursor_, frame_cursor_);
        frame_selection_changed_ = !same_selection(selection_, frame_selection_);
        frame_hover_changed_ = frame_scrollbar_hovered_ != scroll_.scrollbar().hovered();
        frame_focus_changed_ = frame_focused_ != focused_;
        frame_redraw_requested_ = redraw_requested_.exchange(false, std::memory_order_relaxed);
        const auto now = ::GetTickCount64();
        const auto blink_interval = std::max<std::uint64_t>(1, config_.cursor.blink_rate);
        frame_blink_on_ = !config_.cursor.blink || config_.cursor.blink_rate == 0 ||
                          (frame_focused_ && ((now / blink_interval) % 2 == 0));
        frame_blink_changed_ = frame_blink_on_ != blink_on_;
        frame_text_blink_on_ = !config_.text.blink_enable || config_.cursor.blink_rate == 0 ||
                               (frame_focused_ && ((now / blink_interval) % 2 == 0));
        frame_text_blink_changed_ = frame_text_blink_on_ != text_blink_on_;
    }

    void commit_frame_state()
    {
        if (frame_title_changed_ && !config_.title.force_corehost)
        {
            ::SetWindowTextW(window_, utility::as_win32_c_str(frame_window_title_));
        }
        cursor_ = frame_cursor_;
        selection_ = frame_selection_;
        composition_.assign(frame_composition_.begin(), frame_composition_.end());
        composition_x_ = frame_composition_x_;
        composition_y_ = frame_composition_y_;
        focused_ = frame_focused_;
        auto &scrollbar_visual = scroll_.scrollbar();
        scrollbar_visual.set_hovered(frame_scrollbar_hovered_);
        const bool scrollbar_was_animating = scrollbar_visual.animation_active();
        frame_scrollbar_animating_ =
            scrollbar_visual.animate_expand(config_.accessibility.reduce_motion, scrollbar::expand_frames);
        frame_scrollbar_visual_changed_ =
            frame_hover_changed_ || scrollbar_was_animating || frame_scrollbar_animating_;
        blink_on_ = frame_blink_on_;
        text_blink_on_ = frame_text_blink_on_;
        draw_cursor_ = cursor_.visible && focused_ && scroll_.pixels() == 0.0 && !selection_.active &&
                       composition_.empty() && (cursor_.blinking ? blink_on_ : true);
        frame_draw_cursor_ = draw_cursor_;
        frame_only_blink_change_ =
            frame_blink_changed_ &&
            !(frame_changed_ || frame_resized_ || frame_cursor_changed_ || frame_selection_changed_ ||
              frame_hover_changed_ || frame_scrollbar_animating_ || frame_scrollbar_visual_changed_ ||
              frame_focus_changed_ || frame_text_blink_changed_ || frame_redraw_requested_ || frame_dpi_changed_);
    }

    [[nodiscard]] bool should_present() const noexcept
    {
        return frame_changed_ || frame_resized_ || frame_cursor_changed_ || frame_selection_changed_ ||
               frame_hover_changed_ || frame_scrollbar_animating_ || frame_scrollbar_visual_changed_ ||
               frame_focus_changed_ || frame_blink_changed_ || frame_text_blink_changed_ ||
               frame_redraw_requested_ || frame_dpi_changed_;
    }

    void present_frame()
    {
        presenter_.resize(frame_width_, frame_height_);
        scroll_.set_client_size(static_cast<float>(frame_width_), static_cast<float>(frame_height_));

        if (frame_scroll_changed_)
        {
            row_cache_.apply_prepared_scrolled_rows(frame_columns_, frame_rows_);
        }
        else if (frame_changed_)
        {
            row_cache_.apply_prepared_updates(frame_columns_, frame_rows_);
        }
        if (frame_changed_ && text_changed_callback_)
        {
            text_changed_callback_(text_changed_callback_data_);
        }
        if (atlas_upload_requested_.exchange(false, std::memory_order_relaxed))
        {
            glyphs_.mark_dirty();
        }
        if (frame_redraw_requested_ || frame_changed_)
        {
            LOG2("redraw rows: %zu %zu %zu %zu %zu changed=%d screen=%04x cell0=%04x",
                 row_cache_.row_nonspace(frame_columns_, 0), row_cache_.row_nonspace(frame_columns_, 1),
                 row_cache_.row_nonspace(frame_columns_, 2), row_cache_.row_nonspace(frame_columns_, 3),
                 row_cache_.row_nonspace(frame_columns_, frame_rows_ - 1), frame_changed_ ? 1 : 0,
                 snapshot_.primary_at(0, 0), row_cache_.cell_at(0, 0, frame_columns_).primary());
        }
        std::optional<RECT> dirty;
        if (frame_dirty_valid_)
        {
            dirty = frame_dirty_;
            LOG2("present dirty=%ld,%ld-%ld,%ld", frame_dirty_.left, frame_dirty_.top, frame_dirty_.right,
                 frame_dirty_.bottom);
        }
        if (scroll_.pixels() > 0.0)
        {
            // Partial Present exposes the cleared backbuffer while scrolled;
            // present the complete frame until back at the bottom.
            dirty.reset();
        }

        if (frame_only_blink_change_ && quads_.cursor_index() < quads_.text_count())
        {
            presenter_.present(glyphs_, quads_, dirty, true, frame_draw_cursor_);
        }
        else if (frame_scrollbar_visual_changed_ && !(frame_resized_ ||
                 frame_scroll_changed_ || frame_dpi_changed_ || frame_selection_changed_ ||
                 frame_focus_changed_ || frame_text_blink_changed_ || frame_redraw_requested_ ||
                 frame_changed_ || frame_cursor_changed_ || frame_blink_changed_))
        {
            build_scrollbar_quads();
            compose_quads();
            presenter_.present(glyphs_, quads_, dirty, false, frame_draw_cursor_);
        }
        else
        {
            const bool full_content = frame_resized_ || frame_scroll_changed_ || frame_dpi_changed_ ||
                                      frame_selection_changed_ || frame_focus_changed_ ||
                                      frame_text_blink_changed_ || frame_redraw_requested_ ||
                                      row_cache_.dirty_full();
            if (full_content)
            {
                build_content_quads(true);
            }
            else if (frame_changed_)
            {
                build_content_quads(false);
            }
            build_cursor_quads();
            if (full_content || frame_scrollbar_visual_changed_)
            {
                build_scrollbar_quads();
            }
            compose_quads();
            LOG2("quads=%zu colorquads=%zu scrollf=%.3f", quads_.text_count(), quads_.color_count(),
                 scroll_.fraction());
            presenter_.present(glyphs_, quads_, dirty, false, frame_draw_cursor_);
        }
        LOG2("render done");
        publish_presented_scroll();
    }

    void publish_presented_scroll() noexcept
    {
        const auto row = static_cast<std::uint64_t>(scroll_.current_row() & 0xffffffffU);
        const auto history = static_cast<std::uint64_t>(scroll_.history_size() & 0xffffffffU);
        presented_scroll_.store((history << 32U) | row, std::memory_order_release);
    }

    void run()
    {
        LOG2("render thread start");
        presenter_.initialize(window_, text_, config_.font, palette());
        LOG2("render initialized");
        LOG2("render first frame");
        bool cursor_dirty = true;
        bool first_frame = true;
        bool force_full_redraw = false;
        renderer_view next{1, 1};

        for (;;)
        {
            if (thread_host_.stop_requested())
            {
                break;
            }

            if (snapshot_.poll(next))
            {
                snapshot_.adopt(std::move(next));
                cursor_dirty = true;
                first_frame = true;
            }

            if (snapshot_.try_pop(next))
            {
                snapshot_.adopt(std::move(next));
                cursor_dirty = true;
                first_frame = true;
            }

            if (presenter_.take_full_redraw())
            {
                force_full_redraw = true;
            }

            auto timeout = wait_timeout();
            if (first_frame)
            {
                timeout = 0;
                first_frame = false;
            }

            if (wait_for_next_frame(timeout))
            {
                break;
            }

            sample_frame(cursor_dirty, force_full_redraw);
            force_full_redraw = false;
            commit_frame_state();
            compute_dirty_rect();
            cursor_dirty = false;

            if (!should_present())
            {
                continue;
            }

            try
            {
                present_frame();
            }
            catch (const winrt::hresult_error &error)
            {
                if (!renderer_device_recovery::is_device_lost_error(error))
                {
                    throw;
                }
                LOG2("device lost detected hr=%08x", static_cast<unsigned>(error.code()));
                if (!presenter_.recover_device(window_, text_, glyphs_, config_.font, palette(),
                                               thread_host_.stop_event()))
                {
                    LOG2("device lost recovery exhausted; closing window");
                    thread_host_.request_stop();
                    thread_host_.stop_event().set();
                    (void)::PostMessageW(window_, WM_CLOSE, 0, 0);
                    break;
                }
                cursor_dirty = true;
                first_frame = true;
            }
        }

        presenter_.reset();
    }
    [[nodiscard]] const console_palette &palette() const noexcept
    {
        return scheme_.palette;
    }

    UINT frame_width_{};
    UINT frame_height_{};
    bool frame_dpi_changed_{};
    uitext::cell_metrics frame_metrics_{};
    double frame_row_height_{};
    std::size_t frame_columns_{};
    std::size_t frame_rows_{};
    bool frame_resized_{};
    bool frame_scroll_changed_{};
    bool frame_changed_{};
    screen::cursor_state frame_cursor_{};
    screen::selection_range frame_selection_{};
    std::u16string_view frame_composition_{};
    std::size_t frame_composition_x_{};
    std::size_t frame_composition_y_{};
    bool frame_focused_{};
    bool frame_scrollbar_hovered_{};
    bool frame_title_changed_{};
    std::u16string frame_window_title_;
    bool frame_cursor_changed_{};
    bool frame_selection_changed_{};
    bool frame_hover_changed_{};
    bool frame_focus_changed_{};
    bool frame_redraw_requested_{};
    bool frame_blink_on_{};
    bool frame_text_blink_on_{};
    bool frame_blink_changed_{};
    bool frame_text_blink_changed_{};
    bool frame_scrollbar_animating_{};
    bool frame_scrollbar_visual_changed_{};
    std::atomic<std::uint64_t> presented_scroll_{};
    bool frame_only_blink_change_{};
    bool frame_draw_cursor_{};
    bool frame_dirty_valid_{};
    RECT frame_dirty_{};

    renderer_snapshot_state snapshot_;
    HWND window_{};
    renderer_presenter presenter_;
    const corehost_config &config_;
    const color_scheme &scheme_;

    std::array<uitext::font_fallback_entry, max_font_fallbacks> fallback_families_;
    uitext::text_engine text_;
    renderer_glyph_cache glyphs_{text_};
    UINT dpi_ = 96;
    utility::raw_u16buffer fallback_title_;
    renderer_thread_host thread_host_;
    renderer_scroll_state scroll_;
    renderer_row_cache row_cache_;
    renderer_row_quad_cache row_quads_;
    renderer_quad_cache content_quads_;
    renderer_quad_cache cursor_quads_;
    renderer_quad_cache scrollbar_quads_;
    renderer_quad_cache quads_;
    renderer_grid_painter grid_painter_;
    std::uint64_t bell_count_{};
    screen::cursor_state cursor_{};
    screen::selection_range selection_{};
    screen::cell_hyperlink hovered_hyperlink_{screen::no_cell_hyperlink};
    utility::raw_u16buffer composition_;
    std::size_t composition_x_{};
    std::size_t composition_y_{};
    bool focused_{true};
    bool blink_on_{true};
    bool text_blink_on_{true};
    bool has_blinking_text_{};
    bool draw_cursor_{true};
    // UI-thread inputs and renderer-thread outputs. grid_size packs columns in
    // the high 32 bits and rows in the low 32 bits so both are observed together.
    // Zero means "not sampled yet"; the first compositor tick must perform a
    // full resize even when the console already has the default grid size.
    std::atomic<std::uint64_t> grid_size_{0};
    text_changed_callback text_changed_callback_{};
    void *text_changed_callback_data_{};
    std::atomic_bool redraw_requested_{};
    std::atomic_bool atlas_upload_requested_{};
};

} // namespace corehost::window
