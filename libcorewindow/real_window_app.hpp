#pragma once

#include "condrv_io.hpp"
#include "condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "real_window_source.hpp"
#include "renderer_view_worker.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"

#include <Windows.h>

#include <cstddef>
#include <string>
#include <utility>

namespace corehost::window
{

// Real-window composition: real HWND input, ConDrv server, console kernel and
// renderer_view worker. Clipboard/UIA/TSF composition are separate modules.
template <typename Transport>
class real_window_app final
{
  public:
    real_window_app(Transport &transport, win32::handle_view server, coreio::io_msg *initial_connect, short width,
                    short height, const corehost_config &config, win32::handle_view transport_stop = {})
        : transport_{transport}, kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height)},
          kernel_ingress_{kernel_}, connection_{server, win32::handle_view{}, win32::handle_view{}, kernel_},
          raw_{kernel_}, server_ingress_{connection_, kernel_ingress_, raw_, server},
          server_{transport_}, pump_{server_ingress_}, server_handle_{server}, transport_stop_{transport_stop},
          window_{width, height}, config_{config}, renderer_{config_, damage_event_}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        coreio::set_server_info(server, input_event_.view());
        if (initial_connect != nullptr && connection_.handle(*initial_connect))
        {
            coreio::complete_io(server_handle_, initial_connect->complete);
        }
    }

    real_window_app(const real_window_app &) = delete;
    real_window_app &operator=(const real_window_app &) = delete;

    ~real_window_app()
    {
        stop_components();
    }

    void request_stop() noexcept
    {
        (void)::SetEvent(quit_.get());
        if (transport_stop_.valid())
        {
            (void)::SetEvent(transport_stop_.get());
        }
    }

    void run()
    {
        
        window_.start();
        
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        submit_view();
        renderer_.start(window_.handle());
        
        server_.start();
        

        const HANDLE waits[] = {
            quit_.get(),
            server_.ready_event().get(),
            server_.stopped_event().get(),
            window_.ready_event().get(),
        };

        for (;;)
        {
            const auto wait = ::WaitForMultipleObjects(4, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 2)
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
                submit_view();
                continue;
            }
            if (wait == WAIT_OBJECT_0 + 3)
            {
                
                window_input_event event;
                bool closed = false;
                while (window_.try_pop(event))
                {
                    closed = handle_input(event) || closed;
                }
                if (closed)
                {
                    break;
                }
                (void)pump_.complete_pending();
                submit_view();
                continue;
            }
            win32::throw_last_error();
        }

        stop_components();
    }

  private:
    bool handle_input(const window_input_event &event)
    {
        switch (event.type)
        {
        case window_input_event::kind::text:
            kernel_.input().push(consoleinput::input_event{
                .type = consoleinput::input_event_type::key,
                .key = consoleinput::key_from_text_character(event.character),
            });
            return false;
        case window_input_event::kind::key:
            kernel_.input().push(consoleinput::input_event{
                .type = consoleinput::input_event_type::key,
                .key = consoleinput::key_event{.key = static_cast<consoleinput::virtual_key>(event.character)},
            });
            return false;
        case window_input_event::kind::commit:
            composition_.clear();
            kernel_ingress_.feed_input(event.text);
            return false;
        case window_input_event::kind::resize:
            kernel_ingress_.apply_resize(static_cast<std::uint16_t>(event.width), static_cast<std::uint16_t>(event.height));
            return false;
        case window_input_event::kind::close:
            return true;
        case window_input_event::kind::composition:
            composition_ = event.text;
            return false;
        case window_input_event::kind::focus:
            return false;
        }
        return false;
    }

    void submit_view()
    {
        renderer_.submit(capture_renderer_view(kernel_, composition_, true));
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
        
        renderer_.stop();
        
        window_.stop_and_join();
        
    }

    Transport &transport_;
    corehost::console::console_kernel kernel_;
    corehost::console::console_kernel_ingress kernel_ingress_;
    corehost::conpty::console_connection_ingress connection_;
    corehost::conpty::console_raw_ingress raw_;
    corehost::conpty::console_server_ingress server_ingress_;
    coreio::condrv_server_source<Transport> server_;
    corehost::conpty::console_server_frame_pump pump_;
    win32::handle_view server_handle_;
    win32::handle_view transport_stop_;
    real_window_source window_;
    corehost_config config_;
    win32::event input_event_{win32::create_tag, true, false};
    win32::event damage_event_{win32::create_tag, false, false};
    renderer_view_worker renderer_;
    std::u16string composition_;
    win32::event quit_{win32::create_tag, true, false};
    bool stopped_{};
};

} // namespace corehost::window