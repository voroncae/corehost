#pragma once

#include "condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "console_ctrl.hpp"
#include "pty_input_source.hpp"
#include "pty_signal_source.hpp"
#include "pseudo_window_source.hpp"
#include "terminal_sink.hpp"
#include "terminal_writer.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/thread.hpp"

#include <Windows.h>

#include <cstddef>

namespace corehost::conpty
{

// Standalone ConPTY composition. It owns the new sources, kernel, ingress and
// terminal sink; it does not use corepty::session or session_loop.
template <typename Transport>
class conpty_app final
{
  public:
    conpty_app(Transport &transport, win32::handle_view vt_in, win32::handle_view vt_out,
               win32::handle_view signal, win32::handle_view server, short width, short height,
               screen::text_measurement text_measurement, bool ambiguous_is_wide,
               unsigned long attached_process_id = 0, bool inherit_cursor = false,
               win32::handle_view transport_stop = {})
        : transport_{transport}, kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height)},
          kernel_ingress_{kernel_, text_measurement, ambiguous_is_wide},
          connection_{server, win32::handle_view{}, win32::handle_view{}, kernel_},
          raw_{kernel_},
          server_ingress_{connection_, kernel_ingress_, raw_, server},
          window_{server}, input_{vt_in}, signal_{signal}, writer_{vt_out}, sink_{writer_},
          server_{transport_}, pump_{server_ingress_}, stop_{win32::create_tag, true, false},
          transport_stop_{transport_stop}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        if (attached_process_id != 0)
        {
            kernel_.processes().add(attached_process_id);
        }

        vtserializer::append_clear_screen(writer_.buffer());
        vtserializer::append_cup(writer_.buffer(), 0, 0);
        writer_.buffer().append_text(u8"\x1b[?9001h");
        if (inherit_cursor)
        {
            vtserializer::append_request_cursor_position(writer_.buffer());
        }
        writer_.flush();
    }

    conpty_app(const conpty_app &) = delete;
    conpty_app &operator=(const conpty_app &) = delete;

    ~conpty_app()
    {
        stop_components();
    }

    void request_stop() noexcept
    {
        (void)::SetEvent(stop_.get());
        if (transport_stop_.valid())
        {
            (void)::SetEvent(transport_stop_.get());
        }
    }

    void run()
    {
        input_.start();
        signal_.start();
        window_.start();
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        server_.start();

        const HANDLE waits[] = {
            stop_.get(),
            input_.ready_event().get(),
            signal_.ready_event().get(),
            server_.ready_event().get(),
            window_.close_requested().get(),
            server_.stopped_event().get(),
            sink_.closed_event().get(),
        };

        for (;;)
        {
            const auto wait = ::WaitForMultipleObjects(7, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 + 5 || wait == WAIT_OBJECT_0)
            {
                break;
            }
            if (wait == WAIT_OBJECT_0 + 4)
            {
                window_close_ = true;
                break;
            }
            if (wait == WAIT_OBJECT_0 + 6)
            {
                terminal_close_ = true;
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1)
            {
                drain_input();
                continue;
            }
            if (wait == WAIT_OBJECT_0 + 2)
            {
                drain_signal();
                continue;
            }
            if (wait == WAIT_OBJECT_0 + 3)
            {
                drain_server();
                continue;
            }
            win32::throw_last_error();
        }

        if (window_close_ || terminal_close_)
        {
            for (const auto process : kernel_.processes().processes())
            {
                delivery_.deliver(static_cast<DWORD>(process), CTRL_CLOSE_EVENT);
            }
        }
        stop_components();
    }

  private:
    void publish()
    {
        const auto output = kernel_.take_output();
        if (output.scroll_lines != 0 || output.alternate_changed || output.viewport_changed || output.damage ||
            output.cursor_changed || output.cursor_visibility_changed || output.cursor_shape_changed)
        {
            sink_.publish(output);
        }
    }

    void drain_input()
    {
        conptyio::pty_input_source::batch batch;
        while (input_.try_pop(batch))
        {
            if (batch.eof)
            {
                raw_.on_input_eof();
            }
            else
            {
                kernel_ingress_.feed_input(std::u16string_view{batch.text.data(), batch.text.size()});
            }
        }
        (void)pump_.complete_pending();
        publish();
    }

    void drain_signal()
    {
        conptyio::pty_signal_source::message message;
        while (signal_.try_pop(message))
        {
            if (message.eof)
            {
                raw_.on_input_eof();
                continue;
            }

            switch (static_cast<conptyio::pty_signal>(message.id))
            {
            case conptyio::pty_signal::resize_window: {
                std::uint32_t packed = 0;
                std::memcpy(&packed, message.payload.data(), sizeof(packed));
                kernel_ingress_.apply_resize(static_cast<std::uint16_t>(packed & 0xFFFFu),
                                              static_cast<std::uint16_t>(packed >> 16));
                break;
            }
            case conptyio::pty_signal::clear_buffer:
                kernel_ingress_.clear();
                break;
            case conptyio::pty_signal::show_hide_window: {
                std::uint16_t visible = 0;
                std::memcpy(&visible, message.payload.data(), sizeof(visible));
                window_.show(visible != 0);
                break;
            }
            case conptyio::pty_signal::set_parent: {
                std::uint64_t parent = 0;
                std::memcpy(&parent, message.payload.data(), sizeof(parent));
                window_.set_parent(reinterpret_cast<HWND>(parent));
                break;
            }
            default:
                break;
            }
        }
        (void)pump_.complete_pending();
        publish();
    }

    void drain_server()
    {
        typename decltype(server_)::frame frame;
        while (server_.try_pop(frame))
        {
            pump_.handle(frame);
        }
        publish();
    }

    void stop_components() noexcept
    {
        if (stopped_)
        {
            return;
        }
        stopped_ = true;
        if (transport_stop_.valid())
        {
            (void)::SetEvent(transport_stop_.get());
        }
        server_.stop_and_join();
        input_.stop_and_join();
        signal_.stop_and_join();
        window_.stop_and_join();
        sink_.stop_and_join();
    }

    Transport &transport_;
    console::console_kernel kernel_;
    console::console_kernel_ingress kernel_ingress_;
    console_connection_ingress connection_;
    console_raw_ingress raw_;
    console_server_ingress server_ingress_;
    conptyio::pseudo_window_source window_;
    conptyio::pty_input_source input_;
    conptyio::pty_signal_source signal_;
    conptyio::terminal_writer writer_;
    conptyio::terminal_sink sink_;
    coreio::condrv_server_source<Transport> server_;
    console_server_frame_pump pump_;
    win32::event stop_;
    win32::handle_view transport_stop_;
    coreio::ctrl_delivery delivery_;
    bool window_close_{};
    bool terminal_close_{};
    bool stopped_{};
};

} // namespace corehost::conpty