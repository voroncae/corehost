#pragma once

#include "renderer_view.hpp"
#include "renderer_view_source.hpp"

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>
#include <utility>

namespace corehost::window
{
// Owns the latest renderer snapshot and the two handoff paths into it:
// an optional synchronous provider and an asynchronous source queue.
class renderer_snapshot_state final
{
  public:
    using view_provider = bool (*)(void *context, renderer_view &view);

    renderer_snapshot_state() = default;
    renderer_snapshot_state(renderer_snapshot_state &&) noexcept = default;
    renderer_snapshot_state &operator=(renderer_snapshot_state &&) noexcept = default;
    renderer_snapshot_state(const renderer_snapshot_state &) = delete;
    renderer_snapshot_state &operator=(const renderer_snapshot_state &) = delete;

    void set_provider(view_provider provider, void *context) noexcept
    {
        provider_ = provider;
        provider_context_ = context;
    }

    [[nodiscard]] bool poll(renderer_view &next)
    {
        return provider_ != nullptr && provider_(provider_context_, next);
    }

    [[nodiscard]] bool try_pop(renderer_view &next)
    {
        return source_.try_pop(next);
    }

    void adopt(renderer_view &&next)
    {
        view_ = std::move(next);
    }

    template <typename Function>
    decltype(auto) with_view(Function &&function)
    {
        return function(view_);
    }

    void submit(renderer_view &&next)
    {
        source_.submit(std::move(next));
    }

    [[nodiscard]] win32::handle_view ready_event() noexcept
    {
        return source_.ready_event();
    }

    void resize(std::size_t columns, std::size_t rows)
    {
        view_.resize(columns, rows);
    }

    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return view_.history_size();
    }

    [[nodiscard]] bool alternate_active() const noexcept
    {
        return view_.alternate_active();
    }

    void set_scroll_row_height(float height) noexcept
    {
        view_.set_scroll_row_height(height);
    }

    void set_cell_metrics(float width, float height) noexcept
    {
        view_.set_cell_metrics(width, height);
    }

    void set_scroll_pixels(double pixels) noexcept
    {
        view_.set_scroll_pixels(pixels);
    }

    [[nodiscard]] double scroll_pixels() const noexcept
    {
        return view_.scroll_pixels();
    }

    void scroll_by_pixels(double pixels) noexcept
    {
        view_.scroll_by_pixels(pixels);
    }

    void copy_scrolled_rows(std::size_t whole, std::vector<screen::row_block> &rows, screen::style_table &styles,
                            std::size_t extra_rows)
    {
        view_.copy_scrolled_rows(whole, rows, styles, extra_rows);
    }

    [[nodiscard]] bool copy_updates(std::vector<screen::row_block> &rows, screen::style_table &styles)
    {
        return view_.copy_updates(rows, styles);
    }

    [[nodiscard]] bool selection_contains(std::size_t x, std::size_t y) const
    {
        return view_.selection_contains(x, y);
    }

    [[nodiscard]] const screen::selection_range &selection() const noexcept
    {
        return view_.selection();
    }

    [[nodiscard]] screen::cursor_state cursor() noexcept
    {
        return view_.state().cursor();
    }

    [[nodiscard]] std::u16string_view ime_composition() const noexcept
    {
        return view_.ime_composition();
    }

    [[nodiscard]] bool has_focus() const noexcept
    {
        return view_.has_focus();
    }

    [[nodiscard]] bool scrollbar_hovered() const noexcept
    {
        return view_.scrollbar_hovered();
    }

    [[nodiscard]] std::uint64_t bell_count() noexcept
    {
        return view_.state().bell_count;
    }

    [[nodiscard]] bool take_title_changed() noexcept
    {
        return view_.state().take_title_changed();
    }

    [[nodiscard]] const auto &title() noexcept
    {
        return view_.state().title;
    }

    [[nodiscard]] const screen::image_fragment *image_of(const screen::cell &value) const noexcept
    {
        return view_.buffer().image_of(value);
    }

    [[nodiscard]] const screen::image_pixels *image_pixels(std::uint32_t image_id) const noexcept
    {
        return view_.buffer().images().pixels(image_id);
    }

    [[nodiscard]] std::uint64_t image_generation(std::uint32_t image_id) const noexcept
    {
        return view_.buffer().images().generation(image_id);
    }

    [[nodiscard]] char16_t primary_at(std::size_t x, std::size_t y) const noexcept
    {
        return view_.buffer().at(x, y).primary();
    }

  private:
    renderer_view view_{1, 1};
    renderer_view_source source_;
    view_provider provider_{};
    void *provider_context_{};
};
} // namespace corehost::window
