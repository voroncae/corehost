#pragma once

#include "condrv_io.hpp"
#include "server_loop.hpp"
#include "source_mailbox.hpp"\n#include "utility/log.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <utility>

namespace corehost::coreio
{

// Standalone ConDrv source. It owns one reader thread and hands one message at
// a time to its consumer. The previous completion is submitted by the next
// READ_IO, matching the driver's piggyback model. It deliberately knows
// nothing about console state, ConPTY, or the old window_console_session.
template <typename Transport>
class condrv_server_source final
{
  public:
    struct frame
    {
        io_msg *message{};
        win32::handle_view done{};
    };

    explicit condrv_server_source(Transport &transport)
        : transport_{transport}, stop_{win32::create_tag, true, false}, done_{win32::create_tag, false, false},
          stopped_{win32::create_tag, true, false}
    {
    }

    condrv_server_source(const condrv_server_source &) = delete;
    condrv_server_source &operator=(const condrv_server_source &) = delete;

    void start()
    {
        thread_ = win32::basic_thread{&condrv_server_source::thread_entry, this, {.name = L"corehost-condrv-source"}};
    }

    void stop_and_join()
    {
        stop_.set();
        if constexpr (requires { transport_.cancel(); })
        {
            transport_.cancel();
        }
        if (thread_.valid())
        {
            (void)::CancelSynchronousIo(thread_.get());
            thread_.join();
        }
    }

    [[nodiscard]] bool try_pop(frame &output)
    {
        return mailbox_.try_pop(output);
    }

    [[nodiscard]] win32::handle_view ready_event() const noexcept
    {
        return mailbox_.ready_event();
    }

    [[nodiscard]] win32::handle_view space_event() const noexcept
    {
        return mailbox_.space_event();
    }

    [[nodiscard]] win32::handle_view reading_event() const noexcept
    {
        return reading_.view();
    }

    [[nodiscard]] win32::handle_view started_event() const noexcept
    {
        return started_.view();
    }

    [[nodiscard]] win32::handle_view stopped_event() const noexcept
    {
        return stopped_.view();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<condrv_server_source *>(self)->run();
        return 0;
    }

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return ::WaitForSingleObject(stop_.get(), 0) == WAIT_OBJECT_0;
    }

    [[nodiscard]] bool push(frame &&value)
    {
        for (;;)
        {
            if (mailbox_.try_push(std::move(value)))
            {
                return true;
            }

            const HANDLE waits[2] = {mailbox_.space_event().get(), stop_.get()};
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
        started_.set();
        struct stop_guard
        {
            win32::event &event;
            ~stop_guard()
            {
                (void)::SetEvent(event.get());
            }
        } guard{stopped_};

        io_msg message{};
        CD_IO_COMPLETE *previous = nullptr;

        for (;;)
        {
            if (stop_requested())
            {
                return;
            }

            const auto result = transport_.read(previous, message);
            reading_.set();
            if (result == read_io_result::got_message)
            {
                done_.reset();
                frame request{&message, done_.view()};
                if (!push(std::move(request)))
                {
                    return;
                }

                const HANDLE waits[2] = {done_.get(), stop_.get()};
                const auto completed = ::WaitForMultipleObjects(2, waits, FALSE, INFINITE);
                if (completed == WAIT_OBJECT_0 + 1)
                {
                    return;
                }
                if (completed != WAIT_OBJECT_0)
                {
                    win32::throw_last_error();
                }
                previous = &message.complete;
                continue;
            }

            if (result == read_io_result::disconnected)
            {
                return;
            }

            if (stop_requested())
            {
                return;
            }
            transport_.wait();
        }
    }

    Transport &transport_;
    win32::event reading_{win32::create_tag, true, false};
    win32::event started_{win32::create_tag, true, false};
    win32::event stop_;
    win32::event done_;
    win32::event stopped_;
    source_mailbox<frame> mailbox_;
    win32::basic_thread thread_;
};

} // namespace corehost::coreio