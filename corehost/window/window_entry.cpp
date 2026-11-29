#include "window_entry.hpp"
#include "config.hpp"

#include "libcorewindow/real_window_app.hpp"
#include "libcoreio/win32_transport.hpp"
#include "window_client_process.hpp"

#include "console_ctrl.hpp"
#include "ntapi/condrv.hpp"

#include <Windows.h>

#include <cstddef>
#include <optional>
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
    real_window_app<coreio::win32_transport> app{transport, server.view(), nullptr,
                                                 static_cast<short>(initial_columns),
                                                 static_cast<short>(initial_rows), effective,
                                                 transport_stop.view()};
    LOG2("window_entry app start");
    try
    {
        app.start();
    }
    catch (const std::exception &error)
    {
        LOG2("window_entry app start failed: %s", error.what());
        return;
    }
    LOG2("window_entry app started");
    std::optional<window_client_process> client;
    for (int attempt = 0; attempt < 3 && !client.has_value(); ++attempt)
    {
        try
        {
            client.emplace(server.view(), title, client_command_line, effective);
        }
        catch (const std::exception &)
        {
            ::Sleep(50);
        }
    }
    LOG2("window_entry app wait");
    app.wait();
    LOG2("window_entry app done");

    coreio::ctrl_delivery delivery;
    if (client.has_value())
    {
        delivery.deliver(client->process_id(), CTRL_CLOSE_EVENT);
        client->wait();
    }
}

} // namespace corehost::window