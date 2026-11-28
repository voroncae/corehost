#pragma once

#include "console_connection_ingress.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"

#include "condrv_io.hpp"

namespace corehost::conpty
{

// Routes one ConDrv message to the appropriate ingress. It does not own a
// server handle or a console session; the caller owns the frame lifetime.
class console_server_ingress final
{
  public:
    console_server_ingress(console_connection_ingress &connection, console::console_kernel_ingress &kernel,
                           console_raw_ingress &raw) noexcept
        : connection_{connection}, kernel_{kernel}, raw_{raw}
    {
    }

    console_server_ingress(const console_server_ingress &) = delete;
    console_server_ingress &operator=(const console_server_ingress &) = delete;

    [[nodiscard]] bool handle(coreio::io_msg &message)
    {
        switch (message.descriptor.Function)
        {
        case CONSOLE_IO_CONNECT:
        case CONSOLE_IO_CREATE_OBJECT:
        case CONSOLE_IO_CLOSE_OBJECT:
        case CONSOLE_IO_DISCONNECT:
            return connection_.handle(message);
        case CONSOLE_IO_RAW_READ:
            return raw_.handle_raw_read(message);
        case CONSOLE_IO_USER_DEFINED:
            return kernel_.handle_api(message);
        default:
            coreio::prepare_completion(message, coreio::error::status_illegal_function);
            return true;
        }
    }

    [[nodiscard]] bool complete_pending()
    {
        return raw_.complete_pending();
    }

  private:
    console_connection_ingress &connection_;
    console::console_kernel_ingress &kernel_;
    console_raw_ingress &raw_;
};

} // namespace corehost::conpty