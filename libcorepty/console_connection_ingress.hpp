#pragma once

#include "console_kernel.hpp"
#include "io_state.hpp"

#include <Windows.h>

namespace corehost::conpty
{

// Connection/object part of the ConDrv server API. It owns the io_state that
// maps client object ids to input/output handles and injects the resulting ids
// into console_api. Raw reads and cooked line editing are intentionally not
// part of this class.
class console_connection_ingress final
{
  public:
    console_connection_ingress(win32::handle_view server, win32::handle_view fixed_input,
                               win32::handle_view fixed_output, console::console_kernel &kernel) noexcept
        : kernel_{kernel}, state_{server, fixed_input, fixed_output, kernel.processes()}
    {
    }

    console_connection_ingress(const console_connection_ingress &) = delete;
    console_connection_ingress &operator=(const console_connection_ingress &) = delete;

    [[nodiscard]] bool handle(coreio::io_msg &message)
    {
        switch (message.descriptor.Function)
        {
        case CONSOLE_IO_CONNECT:
            state_.handle_connect(message);
            update_api();
            return true;
        case CONSOLE_IO_CREATE_OBJECT:
            if (!state_.handle_create_object(message))
            {
                return false;
            }
            update_api();
            return true;
        case CONSOLE_IO_CLOSE_OBJECT:
            state_.handle_close_object(message);
            update_api();
            return true;
        case CONSOLE_IO_DISCONNECT:
            state_.handle_disconnect(message);
            return true;
        default:
            return false;
        }
    }

    [[nodiscard]] bool connected() const noexcept
    {
        return state_.connected();
    }

  private:
    void update_api() noexcept
    {
        auto &api = kernel_.api();
        api.set_input_object(state_.input_id());
        api.set_input_handle(reinterpret_cast<std::uintptr_t>(state_.input().get()));
        api.set_output_object(state_.output_id());
        api.set_output_handle(reinterpret_cast<std::uintptr_t>(state_.output().get()));
        api.set_alternate_object(state_.alternate_output_id());
    }

    console::console_kernel &kernel_;
    coreio::io_state state_;
};

} // namespace corehost::conpty