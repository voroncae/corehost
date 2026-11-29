#include "window_entry.hpp"
#include "config.hpp"

#include "libcorewindow/real_window_app.hpp"
#include "libcoreio/win32_transport.hpp"
#include "window_client_process.hpp"

#include "console_ctrl.hpp"
#include "ntapi/condrv.hpp"
#include "win32/com_apartment.hpp"

#include <Windows.h>

#include <cstddef>

#include "utility/log.hpp"

namespace corehost::window
{
void window_entry(win32::u16cstring_view title, std::u16string client_command_line,
                  const corehost_config &config)
{
    auto server = condrv::create_server_handle();
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    const auto &effective = config;
    const auto initial_columns = effective.console.initial_cols;
    const auto initial_rows = effective.console.initial_rows;
    win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
    real_window_app<coreio::win32_transport> app{transport, server.view(), nullptr,
                                                 static_cast<short>(initial_columns),
                                                 static_cast<short>(initial_rows), effective,
                                                 transport_stop.view()};
    LOG2("window_entry app start");
    app.start();
    LOG2("window_entry app started");
    window_client_process client{server.view(), title, client_command_line, effective};
    LOG2("window_entry app wait");
    app.wait();
    LOG2("window_entry app done");

    coreio::ctrl_delivery delivery;
    delivery.deliver(client.process_id(), CTRL_CLOSE_EVENT);
    client.wait();
}

} // namespace corehost::window