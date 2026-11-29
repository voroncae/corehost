#pragma once

#include "console_output.hpp"
#include "source_mailbox.hpp"

#include "screen_buffer.hpp"
#include "utility/raw_buffer.hpp"

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace corehost::window
{

struct snapshot_cell
{
    screen::cell value;
    utility::raw_u16buffer cluster;
};

struct snapshot_row
{
    std::size_t y{};
    std::size_t begin{};
    std::size_t end{};
    std::vector<snapshot_cell> cells;
};

struct window_snapshot
{
    std::size_t width{};
    std::size_t height{};
    std::uint64_t sequence{};
    screen::cursor_state cursor;
    screen::selection_range selection;
    utility::raw_u16buffer title;
    bool full{};
    std::vector<snapshot_row> rows;
};

// Real-window output sink. It copies only the damaged row ranges into an owned
// snapshot; the renderer never reads live console state.
class window_snapshot_sink final
{
  public:
    window_snapshot_sink() = default;

    window_snapshot_sink(const window_snapshot_sink &) = delete;
    window_snapshot_sink &operator=(const window_snapshot_sink &) = delete;

    void publish(const console::console_output &output)
    {
        if (output.screen == nullptr)
        {
            return;
        }

        window_snapshot snapshot = std::move(recycle_);
        snapshot.title.clear();
        snapshot.width = output.screen->width();
        snapshot.height = output.screen->height();
        snapshot.sequence = ++sequence_;
        if (output.state != nullptr)
        {
            snapshot.cursor = output.state->cursor();
            snapshot.selection = output.state->selection();
            snapshot.title.assign(output.state->title.begin(), output.state->title.end());
        }
        snapshot.full = output.alternate_changed || output.viewport_changed || output.scroll_lines != 0;

        if (snapshot.full)
        {
            snapshot.rows.resize(snapshot.height);
            for (std::size_t y = 0; y < snapshot.height; ++y)
            {
                copy_row(*output.screen, y, 0, snapshot.width, snapshot.rows[y]);
            }
        }
        else
        {
            snapshot.rows.clear();
            for (std::size_t y = 0; y < snapshot.height; ++y)
            {
                const auto begin = output.screen->damage_begin(y);
                const auto end = output.screen->damage_end(y);
                if (begin < end)
                {
                    snapshot_row row;
                    copy_row(*output.screen, y, begin, end, row);
                    snapshot.rows.push_back(std::move(row));
                }
            }
        }

        if (!queue_.try_push(std::move(snapshot)))
        {
            (void)queue_.try_pop(recycle_);
            (void)queue_.try_push(std::move(snapshot));
        }
        output.screen->clear_damage();
    }

    [[nodiscard]] bool try_pop(window_snapshot &output)
    {
        return queue_.try_pop(output);
    }

    [[nodiscard]] win32::handle_view ready_event() const noexcept
    {
        return queue_.ready_event();
    }

    void wait_for_space() noexcept
    {
    }

  private:
    static void copy_row(const screen::screen_buffer &screen, std::size_t y,
                         std::size_t begin, std::size_t end, snapshot_row &row)
    {
        row.y = y;
        row.begin = begin;
        row.end = end;
        row.cells.clear();
        row.cells.reserve(end - begin);
        for (std::size_t x = begin; x < end; ++x)
        {
            const auto &value = screen.at(x, y);
            snapshot_cell cell;
            cell.value = value;
            const auto cluster = screen.cluster_of(y, value);
            cell.cluster.assign(cluster.begin(), cluster.end());
            row.cells.push_back(std::move(cell));
        }
    }

    coreio::source_mailbox<window_snapshot> queue_;
    window_snapshot recycle_;
    std::uint64_t sequence_{};
};

} // namespace corehost::window