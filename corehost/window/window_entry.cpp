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
#include <cstring>
#include "utility/log.hpp"

namespace corehost::window
{
void trace(const char *text) noexcept
{
    HANDLE file = ::CreateFileW(L"C:\\1\\corehostbinary\\entry.log", FILE_APPEND_DATA, FILE_SHARE_READ, nullptr,
                                OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file != INVALID_HANDLE_VALUE)
    {
        DWORD written = 0;
        (void)::WriteFile(file, text, static_cast<DWORD>(std::strlen(text)), &written, nullptr);
        (void)::WriteFile(file, "\n", 1, &written, nullptr);
        ::CloseHandle(file);
    }
}

void window_entry(win32::wcstring_view title, std::wstring client_command_line,
                  const corehost_config &config)
{
    auto server = condrv::create_server_handle();
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    const auto initial_columns = config.window.initial_columns;
    const auto initial_rows = config.window.initial_rows;
    real_window_app<coreio::win32_transport> app{transport, server.view(), nullptr,
                                                 static_cast<short>(initial_columns),
                                                 static_cast<short>(initial_rows), config,
                                                 transport_stop.view()};
    trace("entry");
    LOG2("window_entry app start");
    try
    {
        app.start();
    }
    catch (const std::exception &error)
    {
        trace("app start threw");
        trace(error.what());
        LOG2("window_entry app start failed: %s", error.what());
        return;
    }
    LOG2("window_entry app started");
    trace("app started");
    std::optional<window_client_process> client;
    for (int attempt = 0; attempt < 3 && !client.has_value(); ++attempt)
    {
        try
        {
            client.emplace(server.view(), title, client_command_line, config);
        }
        catch (const std::exception &)
        {
            ::Sleep(50);
        }
    }
    trace("client created");
    LOG2("window_entry app wait");
    app.wait();
    LOG2("window_entry app done");
    trace("app done");

    coreio::ctrl_delivery delivery;
    if (client.has_value())
    {
        delivery.deliver(client->process_id(), CTRL_CLOSE_EVENT);
        client->wait();
    }
}

} // namespace corehost::window