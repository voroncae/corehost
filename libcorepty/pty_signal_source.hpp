#pragma once

#include "signal.hpp"
#include "signal_thread.hpp"
#include "source_mailbox.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>

namespace corehost::conptyio
{

// ConPTY signal source. The existing pty_signal_thread owns the pipe reader;
// this source exposes one exact, protocol-sized message slot and lets the
// consumer apply resize/clear/control outside the reader thread.
class pty_signal_source final
{
  public:
    struct message
    {
        std::array<std::byte, sizeof(std::uint64_t)> payload{};
        std::size_t payload_size{};
        std::uint16_t id{};
        bool eof{};
    };

    static_assert(sizeof(message) == 24);

    explicit pty_signal_source(win32::handle_view pipe)
        : stop_{win32::create_tag, true, false}, consumer_{this}, reader_{pipe, consumer_}
    {
    }

    pty_signal_source(const pty_signal_source &) = delete;
    pty_signal_source &operator=(const pty_signal_source &) = delete;

    void start()
    {
        reader_.start();
    }

    void stop_and_join()
    {
        stop_.set();
        reader_.stop_and_join();
    }

    [[nodiscard]] bool try_pop(message &output)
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

  private:
    struct consumer
    {
        pty_signal_source *owner;

        void on_signal(std::uint16_t id, std::span<const std::byte> payload)
        {
            owner->on_signal(id, payload);
        }

        void on_signal_eof()
        {
            owner->on_signal_eof();
        }
    };

    [[nodiscard]] bool stop_requested() const noexcept
    {
        return ::WaitForSingleObject(stop_.get(), 0) == WAIT_OBJECT_0;
    }

    [[nodiscard]] bool push(message &&value)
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

    void on_signal(std::uint16_t id, std::span<const std::byte> payload)
    {
        if (stop_requested())
        {
            return;
        }

        assert(payload.size() == payload_size_for(id));
        if (payload.size() > 8)
        {
            return;
        }

        message value;
        value.id = id;
        value.payload_size = payload.size();
        std::copy(payload.begin(), payload.end(), value.payload.begin());
        (void)push(std::move(value));
    }

    void on_signal_eof()
    {
        if (stop_requested())
        {
            return;
        }

        message value;
        value.eof = true;
        (void)push(std::move(value));
    }

    win32::event stop_;
    coreio::source_mailbox<message> mailbox_;
    consumer consumer_;
    pty_signal_thread<consumer> reader_;
};

} // namespace corehost::conptyio