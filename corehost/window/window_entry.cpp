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
#include <cstring>\n#include <cwchar>\n#include <cstdlib>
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

    corehost_config effective = config;
    wchar_t module_path[512]{};
    if (::GetModuleFileNameW(nullptr, module_path, static_cast<DWORD>(sizeof(module_path) / sizeof(module_path[0]))) != 0)
    {
        if (std::wcsstr(module_path, L"opaque") != nullptr)
        {
            effective.window.backdrop = backdrop_mode::none;
        }
        else if (std::wcsstr(module_path, L"mica") != nullptr)
        {
            effective.window.backdrop = backdrop_mode::mica;
        }
        else if (std::wcsstr(module_path, L"acrylic") != nullptr)
        {
            effective.window.backdrop = backdrop_mode::acrylic;
        }
        if (std::wcsstr(module_path, L"transparent") != nullptr)
        {
            effective.window.opacity = 160;
        }
    }
    wchar_t backdrop_env[32]{};
    if (::GetEnvironmentVariableW(L"COREHOST_BACKDROP", backdrop_env, static_cast<DWORD>(sizeof(backdrop_env) / sizeof(backdrop_env[0]))) > 0)
    {
        if (::_wcsicmp(backdrop_env, L"none") == 0)
        {
            effective.window.backdrop = backdrop_mode::none;
        }
        else if (::_wcsicmp(backdrop_env, L"mica") == 0)
        {
            effective.window.backdrop = backdrop_mode::mica;
        }
        else if (::_wcsicmp(backdrop_env, L"acrylic") == 0)
        {
            effective.window.backdrop = backdrop_mode::acrylic;
        }
    }

    wchar_t opacity_env[16]{};
    if (::GetEnvironmentVariableW(L"COREHOST_OPACITY", opacity_env, static_cast<DWORD>(sizeof(opacity_env) / sizeof(opacity_env[0]))) > 0)
    {
        const auto opacity = ::_wtoi(opacity_env);
        if (opacity >= 0 && opacity <= 255)
        {
            effective.window.opacity = static_cast<std::uint8_t>(opacity);
        }
    }

    const auto initial_columns = effective.window.initial_columns;
    const auto initial_rows = effective.window.initial_rows;
    real_window_app<coreio::win32_transport> app{transport, server.view(), nullptr,
                                                 static_cast<short>(initial_columns),
                                                 static_cast<short>(initial_rows), effective,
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
            client.emplace(server.view(), title, client_command_line, effective);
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