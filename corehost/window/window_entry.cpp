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
#include <cwchar>
#include <cstdlib>
#include "utility/log.hpp"

namespace corehost::window
{
corehost_config resolve_window_config(const corehost_config &config)
{
    corehost_config effective = config;
    wchar_t module_path[512]{};
    if (::GetModuleFileNameW(nullptr, module_path, static_cast<DWORD>(sizeof(module_path) / sizeof(module_path[0]))) != 0)
    {
        if (std::wcsstr(module_path, L"opaque") != nullptr)
        {
            effective.window_behavior.backdrop = backdrop_mode::none;
        }
        else if (std::wcsstr(module_path, L"mica") != nullptr)
        {
            effective.window_behavior.backdrop = backdrop_mode::mica;
        }
        else if (std::wcsstr(module_path, L"acrylic") != nullptr)
        {
            effective.window_behavior.backdrop = backdrop_mode::acrylic;
        }
        if (std::wcsstr(module_path, L"transparent") != nullptr)
        {
            effective.window_behavior.opacity = 160;
        }
    }
    wchar_t backdrop_env[32]{};
    if (::GetEnvironmentVariableW(L"COREHOST_BACKDROP", backdrop_env, static_cast<DWORD>(sizeof(backdrop_env) / sizeof(backdrop_env[0]))) > 0)
    {
        if (::_wcsicmp(backdrop_env, L"none") == 0)
        {
            effective.window_behavior.backdrop = backdrop_mode::none;
        }
        else if (::_wcsicmp(backdrop_env, L"mica") == 0)
        {
            effective.window_behavior.backdrop = backdrop_mode::mica;
        }
        else if (::_wcsicmp(backdrop_env, L"acrylic") == 0)
        {
            effective.window_behavior.backdrop = backdrop_mode::acrylic;
        }
    }

    wchar_t opacity_env[16]{};
    if (::GetEnvironmentVariableW(L"COREHOST_OPACITY", opacity_env, static_cast<DWORD>(sizeof(opacity_env) / sizeof(opacity_env[0]))) > 0)
    {
        const auto opacity = ::_wtoi(opacity_env);
        if (opacity >= 0 && opacity <= 255)
        {
            effective.window_behavior.opacity = static_cast<std::uint8_t>(opacity);
        }
    }

    wchar_t blink_env[8]{};
    if (::GetEnvironmentVariableW(L"COREHOST_CURSOR_BLINK", blink_env,
                                  static_cast<DWORD>(sizeof(blink_env) / sizeof(blink_env[0]))) > 0 &&
        ::_wtoi(blink_env) == 0)
    {
        effective.cursor.blink = false;
    }
    return effective;
}

void window_entry(win32::wcstring_view title, std::wstring client_command_line,
                  const corehost_config &config)
{
    auto server = condrv::create_server_handle();
    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    const auto effective = resolve_window_config(config);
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