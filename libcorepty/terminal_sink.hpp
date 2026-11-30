#pragma once

#include "console_output.hpp"
#include "render_state.hpp"
#include "source_mailbox.hpp"
#include "terminal_writer.hpp"
#include "utility/log.hpp"
#include "utility/raw_buffer.hpp"

#include "win32/event.hpp"
#include "win32/io.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdlib>
#include <span>
#include <utility>
#include <vector>

namespace corehost::conptyio
{

// ConPTY output sink. The kernel serializes a neutral console_output on its
// own thread into the existing terminal_writer buffer; a dedicated writer
// thread drains the resulting bytes to vt_out. The queue is one batch plus the
// batch currently being written, so a slow terminal cannot grow memory.
class terminal_sink
{
  public:
    explicit terminal_sink(terminal_writer &writer)
        : writer_{writer}, stop_{win32::create_tag, true, false}, idle_{win32::create_tag, false, false},
          closed_{win32::create_tag, true, false}
    {
        thread_ = win32::basic_thread{&terminal_sink::thread_entry, this, {.name = L"corehost-terminal-writer"}};
    }

    ~terminal_sink()
    {
        stop_and_join();
    }

    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    void publish(const console::console_output &output)
    {
        if (stop_requested())
        {
            return;
        }

        const auto snapshot = corepty::render_snapshot::from_flags(
            output.scroll_lines, output.alternate_changed, output.viewport_changed, output.damage,
            output.cursor_changed, output.cursor_visibility_changed, output.cursor_shape_changed);
        corepty::render_snapshot_frame(snapshot, *output.screen, *output.state, writer_.buffer());

        batch bytes{writer_.buffer().bytes().begin(), writer_.buffer().bytes().end()};
        writer_.buffer().clear();
        idle_.reset();
        (void)push(std::move(bytes));
    }

    void wait_for_space() noexcept
    {
    }

    [[nodiscard]] win32::handle_view closed_event() const noexcept
    {
        return closed_.view();
    }

    void wait_for_idle()
    {
        const HANDLE waits[2] = {idle_.get(), stop_.get()};
        const auto wait = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
        if (wait != WAIT_OBJECT_0 && wait != WAIT_OBJECT_0 + 1)
        {
            win32::throw_last_error();
        }
    }

    void stop_and_join()
    {
        if (joined_)
        {
            return;
        }
        joined_ = true;
        stop_.set();
        if (thread_.valid())
        {
            thread_.join();
        }
    }

  private:
    using batch = utility::raw_u8buffer;

    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<terminal_sink *>(self)->run();
        return 0;
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return ::WaitForSingleObject(stop_.get(), 0) == WAIT_OBJECT_0;
    }

    [[nodiscard]] bool push(batch &&value)
    {
        if (stop_requested())
        {
            return false;
        }

        for (;;)
        {
            if (queue_.try_push(std::move(value)))
            {
                return true;
            }

            const HANDLE waits[2] = {queue_.space_event().get(), stop_.get()};
            const auto wait = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 + 1)
            {
                return false;
            }
            if (wait != WAIT_OBJECT_0)
            {
                win32::throw_last_error();
            }
        }
    }

    void run()
    {
        for (;;)
        {
            batch bytes;
            if (!queue_.try_pop(bytes))
            {
                const HANDLE waits[2] = {queue_.ready_event().get(), stop_.get()};
                const auto wait = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (wait == WAIT_OBJECT_0 + 1)
                {
                    return;
                }
                if (wait != WAIT_OBJECT_0)
                {
                    win32::throw_last_error();
                }
                if (!queue_.try_pop(bytes))
                {
                    continue;
                }
            }

            if (!bytes.empty())
            {
                const auto result =
                    win32::write_all(writer_.output(), std::span<const char8_t>{bytes.data(), bytes.size()});
                if (result.closed())
                {
                    (void)::SetEvent(closed_.get());
                    idle_.set();
                    return;
                }
                if (result.failed())
                {
                    LOG("terminal_sink: write failed error=%u", static_cast<unsigned>(result.error));
                    (void)::SetEvent(closed_.get());
                    idle_.set();
                    return;
                }
            }
            idle_.set();
        }
    }

    terminal_writer &writer_;
    win32::event stop_;
    win32::event idle_;
    win32::event closed_;
    coreio::source_mailbox<batch> queue_;
    win32::basic_thread thread_;
    bool joined_{};
};

} // namespace corehost::conptyio