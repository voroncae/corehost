#pragma once

#include "source_mailbox.hpp"

#include "utility/raw_buffer.hpp"
#include "utf8.hpp"
#include "vt_input_thread.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cstddef>
#include <span>
#include <string>
#include <utility>

namespace corehost::conptyio
{

// ConPTY vt_in source. It owns the existing vt_input_thread and publishes
// decoded input batches through a one-slot mailbox. It does not touch console
// state, terminal_writer, or the old session.
class pty_input_source final
{
  public:
    struct batch
    {
        utility::raw_u16buffer text;
        bool eof{};
    };

    explicit pty_input_source(win32::handle_view vt_in)
        : stop_{win32::create_tag, true, false}, consumer_{this}, reader_{vt_in, consumer_}
    {
    }

    pty_input_source(const pty_input_source &) = delete;
    pty_input_source &operator=(const pty_input_source &) = delete;

    void start()
    {
        reader_.start();
    }

    void stop_and_join()
    {
        stop_.set();
        reader_.stop_and_join();
    }

    [[nodiscard]] bool try_pop(batch &output)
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
    [[nodiscard]] bool stop_requested() const noexcept
    {
        return ::WaitForSingleObject(stop_.get(), 0) == WAIT_OBJECT_0;
    }

    struct consumer
    {
        pty_input_source *owner;

        void on_input_bytes(std::span<const std::byte> bytes)
        {
            owner->on_input_bytes(bytes);
        }

        void on_input_eof()
        {
            owner->on_input_eof();
        }
    };

    [[nodiscard]] bool push(batch &&value)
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

    void on_input_bytes(std::span<const std::byte> bytes)
    {
        if (stop_requested())
        {
            return;
        }

        decoder_.decode(std::span<const char8_t>{reinterpret_cast<const char8_t *>(bytes.data()), bytes.size()}, text_);
        if (text_.empty())
        {
            return;
        }

        batch value;
        value.text.assign(text_.begin(), text_.end());
        text_.clear();
        (void)push(std::move(value));
    }

    void on_input_eof()
    {
        if (stop_requested())
        {
            return;
        }

        batch value;
        value.eof = true;
        (void)push(std::move(value));
    }

    win32::event stop_;
    coreio::source_mailbox<batch> mailbox_;
    consumer consumer_;
    vt_input_thread<consumer> reader_;
    vtparser::utf8_decoder decoder_;
    utility::raw_u16buffer text_;
};

} // namespace corehost::conptyio