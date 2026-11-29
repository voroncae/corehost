#include "window_connected_entry.hpp"

#include "window_entry.hpp"

#include "libcoreio/win32_transport.hpp"
#include "libcorewindow/real_window_app.hpp"

#include "utility/log.hpp"
#include "win32/event.hpp"

namespace corehost::window
{

void window_connected_entry(win32::handle_view server, coreio::io_msg &initial_connect, short width, short height,
                            const corehost_config &config)
{
    const auto effective = resolve_window_config(config);
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{server, server_event.view(), transport_stop.view()};
    real_window_app<coreio::win32_transport> app{transport, server, &initial_connect,
                                                 static_cast<short>(width > 0 ? width : effective.console.initial_cols),
                                                 static_cast<short>(height > 0 ? height : effective.console.initial_rows),
                                                 effective, transport_stop.view()};
    LOG2("window connected entry start");
    try
    {
        app.start();
    }
    catch (const std::exception &error)
    {
        LOG2("window connected entry start failed: %s", error.what());
        return;
    }
    app.wait();
    LOG2("window connected entry done");
}

} // namespace corehost::window