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
#include "renderer_quad_cache.hpp"
#include "renderer_quad_utils.hpp"
#include "renderer_config.hpp"
#include "renderer_glyph_cache.hpp"
#include "renderer_grid_painter.hpp"
#include "renderer_thread_host.hpp"
#include "renderer_scroll_state.hpp"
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
        : columns{1}, rows{1},
          config_{config}, scheme_{select_scheme(config.color, true)},
          fallback_families_{make_fallback_families(config.font)},
          fallback_count_{make_fallback_count(config.font)},
          text_{std::span<const uitext::font_fallback_entry>{fallback_families_}.first(fallback_count_),
                config.font.size, config.font.ligatures, config.font.variation, config.font.variation_bold,
                config.font.variation_italic, config.font.variation_bold_italic, config.font.anti_alias,
                config.font.rendering_mode},
          grid_painter_{config_, scheme_, snapshot_, row_cache_, glyphs_, quads_, scroll_, presenter_}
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

    void build_quads()
    {
        const renderer_grid_painter::frame frame{
            .columns = columns,
            .rows = rows,
            .hovered_hyperlink = hovered_hyperlink_,
            .composition = {composition_.data(), composition_.size()},
            .composition_x = composition_x_,
            .composition_y = composition_y_,
            .text_blink_on = text_blink_on_,
            .metrics = text_.metrics(),
        };
        has_blinking_text_ = grid_painter_.paint(frame);

        if (draw_cursor_)
        {
            overlay::append_cursor_quad(quads_, cursor_, config_.cursor, row_cache_.cells(), row_cache_.styles(),
                                        columns, rows, frame.metrics.advance,
                                        frame.metrics.ascent + frame.metrics.descent + frame.metrics.line_gap, scheme_,
                                        palette(), static_cast<float>(glyphs_.atlas_size()));
        }

        scroll_.append_scrollbar(quads_, glyphs_, palette(), snapshot_.alternate_active(), columns, rows,
                                 frame.metrics.advance, frame.metrics.ascent + frame.metrics.descent + frame.metrics.line_gap,
                                 dpi_, 1.0f / static_cast<float>(glyphs_.atlas_size()));

    }
    DWORD wait_timeout() const noexcept
    {
        return renderer_wait::blink_timeout(config_, has_blinking_text_, focused_, cursor_, selection_, composition_,
                                            scroll_.pixels());
    }

    void run()
    {
        LOG2("render thread start");
        presenter_.initialize(window_, text_, config_.font, palette());
        LOG2("render initialized");
        LOG2("render first frame");
        bool cursor_dirty = true;
        bool first_frame = true;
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
                scroll_.mark_view_rows_dirty();
                cursor_dirty = true;
                first_frame = true;
            }

            if (snapshot_.try_pop(next))
            {
                snapshot_.adopt(std::move(next));
                scroll_.mark_view_rows_dirty();
                cursor_dirty = true;
                first_frame = true;
            }

            if (presenter_.take_full_redraw())
            {
                columns = 0;
                rows = 0;
            }

            auto timeout = wait_timeout();
            if (first_frame)
            {
                timeout = 0;
                first_frame = false;
            }

            if (scroll_.scrollbar_animation_active())
            {
                // Let the compositor pace animation at the display refresh rate,
                // including high-refresh displays. Handle indexes are
                // WAIT_OBJECT_0 + n; a compositor tick is WAIT_OBJECT_0 + count.
                HANDLE waits[] = {thread_host_.stop_event().get(), thread_host_.wake_event().get(), snapshot_.ready_event().get()};
                const auto result = ::DCompositionWaitForCompositorClock(3, waits, INFINITE);
                if (result == WAIT_FAILED)
                {
                    win32::throw_last_error();
                }
                if (result == WAIT_OBJECT_0)
                {
                    break;
                }
            }
            else
            {
                const auto wait = win32::wait_any(thread_host_.stop_event(), thread_host_.wake_event(), snapshot_.ready_event(), timeout);
                if (wait.abandoned() || (wait.signaled() && wait.index == 0))
                {
                    break;
                }
            }

            UINT width{};
            UINT height{};
            if (!presenter_.sample_client_size(window_, width, height))
            {
                win32::throw_last_error();
            }
            const auto dpi = ::GetDpiForWindow(window_);
            const bool dpi_changed = dpi != 0 && dpi != dpi_;
            if (dpi_changed)
            {
                dpi_ = dpi;
                text_.set_size(config_.font.size * static_cast<float>(dpi_) / 96.0f);
                glyphs_.reset();
                cursor_dirty = true;
            }
            const auto metrics = text_.metrics();
            const auto scrollbar_width = scrollbar::default_width * static_cast<float>(dpi) / 96.0f;
            const auto content_width = std::max(1.0f, static_cast<float>(width) - scrollbar_width);
            const auto desired_columns =
                std::max<std::size_t>(1, static_cast<std::size_t>(content_width / metrics.advance));
            const auto row_height_px = static_cast<double>(metrics.ascent + metrics.descent + metrics.line_gap);
            const auto desired_rows = std::max<std::size_t>(
                1, static_cast<std::size_t>(static_cast<float>(height) / (metrics.ascent + metrics.descent + metrics.line_gap)));
            bool changed = false;
            bool scroll_changed = false;
            bool focused = false;
            bool scrollbar_hovered = false;
            bool title_changed = false;
            std::u16string window_title;
            screen::cursor_state cursor{};
            screen::selection_range selection{};
            std::u16string_view ime_composition;
            std::size_t ime_composition_x{};
            std::size_t ime_composition_y{};

            {
                bool resized = false;
                if (desired_columns != columns || desired_rows != rows)
                {
                    LOG2("console resize old=%zux%zu new=%zux%zu", columns, rows, desired_columns, desired_rows);
                    snapshot_.resize(desired_columns, desired_rows);
                    columns = desired_columns;
                    rows = desired_rows;
                    assert(desired_columns <= 0xFFFFFFFFu && desired_rows <= 0xFFFFFFFFu);
                    grid_size_.store((static_cast<std::uint64_t>(desired_columns) << 32) | static_cast<std::uint64_t>(desired_rows), std::memory_order_relaxed);
                    thread_host_.notify_grid();
                    row_cache_.reset(columns, rows);
                    resized = true;
                }

                scroll_changed = snapshot_.with_view([&](renderer_view &view) {
                    return scroll_.update(view, row_cache_, rows, metrics.advance, row_height_px, resized);
                });
                if (!scroll_changed)
                {
                    changed = snapshot_.with_view(
                        [&](renderer_view &view) { return row_cache_.prepare_updates(view) != 0; });
                }
                else
                {
                    changed = true;
                }

                cursor = snapshot_.cursor();
                selection = snapshot_.selection();
                ime_composition = snapshot_.ime_composition();
                ime_composition_x = cursor.x;
                ime_composition_y = cursor.y;
                focused = snapshot_.has_focus();
                scrollbar_hovered = snapshot_.scrollbar_hovered();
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
                if (snapshot_.take_title_changed())
                {
                    window_title.assign(snapshot_.title().begin(), snapshot_.title().end());
                    if (window_title.empty())
                    {
                        window_title.assign(fallback_title_.begin(), fallback_title_.end());
                    }
                    LOG2("window title changed len=%zu", window_title.size());
                    title_changed = true;
                }
            }

            if (title_changed && !config_.title.force_corehost)
            {
                ::SetWindowTextW(window_, utility::as_win32_c_str(window_title));
            }

            const bool cursor_changed = cursor_dirty || !same_cursor(cursor_, cursor);
            const bool selection_changed = !same_selection(selection_, selection);
            const bool hover_changed = scrollbar_hovered != scroll_.hovered();
            const bool focus_changed = focused != focused_;
            const auto now = ::GetTickCount64();
            const bool redraw_requested = redraw_requested_.exchange(false, std::memory_order_relaxed);
            const auto blink_interval = std::max<std::uint64_t>(1, config_.cursor.blink_rate);
            const bool blink_on = !config_.cursor.blink || config_.cursor.blink_rate == 0 ||
                                  (focused && ((now / blink_interval) % 2 == 0));
            const bool blink_changed = blink_on != blink_on_;
            const auto text_blink_interval = std::max<std::uint64_t>(1, config_.cursor.blink_rate);
            const bool text_blink_on =
                !config_.text.blink_enable || config_.cursor.blink_rate == 0 ||
                (focused && ((now / text_blink_interval) % 2 == 0));
            const bool text_blink_changed = text_blink_on != text_blink_on_;

            RECT dirty_rect{};
            bool dirty_valid = false;
            {
                auto include = [&](LONG left, LONG top, LONG right, LONG bottom) {
                    left = std::clamp<LONG>(left, 0, static_cast<LONG>(width));
                    top = std::clamp<LONG>(top, 0, static_cast<LONG>(height));
                    right = std::clamp<LONG>(right, 0, static_cast<LONG>(width));
                    bottom = std::clamp<LONG>(bottom, 0, static_cast<LONG>(height));
                    if (left >= right || top >= bottom)
                    {
                        return;
                    }
                    if (!dirty_valid)
                    {
                        dirty_rect = RECT{left, top, right, bottom};
                        dirty_valid = true;
                    }
                    else
                    {
                        dirty_rect.left = std::min(dirty_rect.left, left);
                        dirty_rect.top = std::min(dirty_rect.top, top);
                        dirty_rect.right = std::max(dirty_rect.right, right);
                        dirty_rect.bottom = std::max(dirty_rect.bottom, bottom);
                    }
                };
                const bool full_dirty = scroll_changed || dpi_changed || selection_changed || hover_changed ||
                                        focus_changed || text_blink_changed || scroll_.scrollbar_animation_active() || redraw_requested;
                if (full_dirty)
                {
                    include(0, 0, static_cast<LONG>(width), static_cast<LONG>(height));
                }
                else if (changed && !scroll_changed)
                {
                    const auto scan_row = [&](std::size_t y) {
                        if (y >= row_cache_.update_count() || y >= rows)
                            return;
                        const auto &row = row_cache_.update_row(y);
                        if (row.cells.empty())
                            return;
                        for (std::size_t x = 0; x < columns; ++x)
                        {
                            if (row.cells[x] != row_cache_.cell_at(x, y, columns))
                            {
                                include(0, static_cast<LONG>(std::floor(static_cast<float>(y) * static_cast<float>(row_height_px))),
                                        static_cast<LONG>(width),
                                        static_cast<LONG>(std::ceil(static_cast<float>(y + 1) * static_cast<float>(row_height_px))));
                                break;
                            }
                        }
                    };
                    row_cache_.visit_dirty_rows(rows, scan_row);
                }
                if (cursor_changed || blink_changed)
                {
                    const auto cursor_extent = [&](const screen::cursor_state &value) {
                        if (!value.visible || value.x >= columns || value.y >= rows)
                        {
                            return;
                        }
                        include(static_cast<LONG>(std::floor(static_cast<float>(value.x) * metrics.advance)),
                                static_cast<LONG>(std::floor(static_cast<float>(value.y) * static_cast<float>(row_height_px))),
                                static_cast<LONG>(std::ceil(static_cast<float>(value.x + 1) * metrics.advance)),
                                static_cast<LONG>(std::ceil(static_cast<float>(value.y + 1) * static_cast<float>(row_height_px))));
                    };
                    cursor_extent(cursor_);
                    cursor_extent(cursor);
                }
                if (!dirty_valid)
                {
                    include(0, 0, static_cast<LONG>(width), static_cast<LONG>(height));
                }
            }

            cursor_ = cursor;
            selection_ = selection;
            composition_.assign(ime_composition.begin(), ime_composition.end());
            composition_x_ = ime_composition_x;
            composition_y_ = ime_composition_y;
            focused_ = focused;
            scroll_.set_hovered(scrollbar_hovered);
            const bool scrollbar_animating =
                scroll_.animate_expand(config_.accessibility.reduce_motion, scrollbar::expand_frames);
            blink_on_ = blink_on;
            text_blink_on_ = text_blink_on;
            draw_cursor_ = cursor_.visible && focused_ && scroll_.pixels() == 0.0 && !selection_.active && composition_.empty() &&
                           (cursor_.blinking ? blink_on_ : true);
            cursor_dirty = false;
            const bool only_blink_change =
                blink_changed && !(changed || cursor_changed || selection_changed || hover_changed || scrollbar_animating ||
                                   focus_changed || text_blink_changed || redraw_requested || dpi_changed);
            try
            {
                presenter_.resize(width, height);
                scroll_.set_client_size(static_cast<float>(width), static_cast<float>(height));

                if (changed || cursor_changed || selection_changed || hover_changed || scrollbar_animating ||
                    focus_changed || blink_changed || text_blink_changed || redraw_requested || dpi_changed)
                {
                    if (scroll_changed || scroll_.pixels() > 0.0)
                    {
                        row_cache_.apply_prepared_scrolled_rows(columns, rows);
                    }
                    else if (changed)
                    {
                        row_cache_.apply_prepared_updates(columns, rows);
                    }
                    if (changed && text_changed_callback_)
                    {
                        text_changed_callback_(text_changed_callback_data_);
                    }
                    if (atlas_upload_requested_.exchange(false, std::memory_order_relaxed))
                    {
                        glyphs_.mark_dirty();
                    }
                    if (redraw_requested || changed)
                    {
                        LOG2("redraw rows: %zu %zu %zu %zu %zu changed=%d screen=%04x cell0=%04x",
                             row_cache_.row_nonspace(columns, 0), row_cache_.row_nonspace(columns, 1),
                             row_cache_.row_nonspace(columns, 2), row_cache_.row_nonspace(columns, 3),
                             row_cache_.row_nonspace(columns, rows - 1), changed ? 1 : 0,
                             snapshot_.primary_at(0, 0),
                             row_cache_.cell_at(0, 0, columns).primary());
                    }
                    std::optional<RECT> dirty;
                    if (dirty_valid)
                    {
                        dirty = dirty_rect;
                    }

                    if (only_blink_change && quads_.cursor_index() < quads_.text_count())
                    {
                        presenter_.present(glyphs_, quads_, dirty, true, draw_cursor_);
                    }
                    else
                    {
                        build_quads();
                        LOG2("quads=%zu colorquads=%zu scrollf=%.3f", quads_.text_count(), quads_.color_count(),
                             scroll_.fraction());
                        presenter_.present(glyphs_, quads_, dirty, false, draw_cursor_);
                    }
                    LOG2("render done");
                }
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

    // Zero means "not sampled yet"; the first compositor tick must perform a
    // full row copy even when the console already has the default grid size.
    std::size_t columns{};
    std::size_t rows{};

    renderer_snapshot_state snapshot_;
    HWND window_{};
    renderer_presenter presenter_;
    const corehost_config &config_;
    const color_scheme &scheme_;
    [[nodiscard]] const console_palette &palette() const noexcept
    {
        return scheme_.palette;
    }

    std::array<uitext::font_fallback_entry, max_font_fallbacks> fallback_families_;
    std::size_t fallback_count_{};
    uitext::text_engine text_;
    renderer_glyph_cache glyphs_{text_};
    UINT dpi_ = 96;
    utility::raw_u16buffer fallback_title_;
    renderer_thread_host thread_host_;
    renderer_scroll_state scroll_;
    renderer_row_cache row_cache_;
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
    std::atomic<std::uint64_t> grid_size_{(static_cast<std::uint64_t>(1) << 32) | 1};
    text_changed_callback text_changed_callback_{};
    void *text_changed_callback_data_{};
    std::atomic_bool stop_{};
    std::atomic_bool redraw_requested_{};
    std::atomic_bool atlas_upload_requested_{};
};

} // namespace corehost::window
