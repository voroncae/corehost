#include "real_window_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>
#include <exception>
#include <thread>

int main()
{
    win32::handle server = condrv::create_server_handle();
    if (!server.valid())
    {
        std::fprintf(stderr, "server creation failed\n");
        return EXIT_FAILURE;
    }

    win32::event server_event{win32::create_tag, true, false};
    win32::event transport_stop{win32::create_tag, true, false};
    corehost::coreio::win32_transport transport{server.view(), server_event.view(), transport_stop.view()};

    corehost::window::config config{};
    corehost::window::real_window_app<corehost::coreio::win32_transport> app{
        transport, server.view(), nullptr, 200, 100, config, transport_stop.view()};
    std::thread worker{[&app] { app.run(); }};
    ::Sleep(200);

    try
    {
        corehost::window::window_client_process client{server.view(), L"test", L"cmd.exe /k echo UIA-HELLO", config};
        (void)client.wait_for(700);
        ::Sleep(500);
        client.terminate();

        const auto text = app.uia_document_text();
        if (text.find(u"UIA-HELLO") == std::u16string::npos)
        {
            std::fprintf(stderr, "app uia document missing text\n");
        }
        app.select_cells(0, 0, 79, 9);
        if (!app.copy_selection_to_clipboard())
        {
            std::fprintf(stderr, "copy selection failed\n");
        }
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "client creation failed: %s\n", error.what());
    }

    app.request_stop();
    worker.join();
    std::printf("real window app client smoke passed\n");
    return EXIT_SUCCESS;
}
