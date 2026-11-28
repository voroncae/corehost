#pragma once

#include "condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "pseudo_window_source.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cstddef>
#include <cstdio>

namespace corehost::conpty
{

// Console-only defterm composition. It has no vt_in/vt_out/signal pipe and no
// terminal writer; clients read the kernel screen directly through the server.
template <typename Transport>
class defterm_app final
{
  public:
    defterm_app(Transport &transport, win32::handle_view server, coreio::io_msg *initial_connect,
                short width, short height, win32::handle_view transport_stop = {})
        : transport_{transport}, kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height)},
          kernel_ingress_{kernel_},
          connection_{server, win32::handle_view{}, win32::handle_view{}, kernel_},
          raw_{kernel_}, server_ingress_{connection_, kernel_ingress_, raw_, server}, window_{server},
          server_{transport_}, pump_{server_ingress_}, server_handle_{server}, transport_stop_{transport_stop}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        kernel_.state().measurement = screen::text_measurement::graphemes;
        kernel_.state().ambiguous_is_wide = true;

        if (initial_connect != nullptr && connection_.handle(*initial_connect))
        {
            coreio::complete_io(server_handle_, initial_connect->complete);
        }
    }

    defterm_app(const defterm_app &) = delete;
    defterm_app &operator=(const defterm_app &) = delete;

    ~defterm_app()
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
        window_.start();
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        server_.start();

        const HANDLE waits[] = {
            stop_.get(),
            server_.ready_event().get(),
            server_.stopped_event().get(),
            window_.close_requested().get(),
        };

        for (;;)
        {
            const auto wait = ::WaitForMultipleObjects(4, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 2 || wait == WAIT_OBJECT_0 + 3)
            {
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1)
            {
                typename decltype(server_)::frame frame;
                while (server_.try_pop(frame))
                {
                    pump_.handle(frame);
                }
                (void)kernel_.take_output();
                continue;
            }
            win32::throw_last_error();
        }

        stop_components();
    }

  private:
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
        window_.stop_and_join();
    }

    Transport &transport_;
    console::console_kernel kernel_;
    console::console_kernel_ingress kernel_ingress_;
    console_connection_ingress connection_;
    console_raw_ingress raw_;
    console_server_ingress server_ingress_;
    conptyio::pseudo_window_source window_;
    coreio::condrv_server_source<Transport> server_;
    console_server_frame_pump pump_;
    win32::handle_view server_handle_;
    win32::handle_view transport_stop_;
    win32::event stop_{win32::create_tag, true, false};
    bool stopped_{};
};

} // namespace corehost::conpty