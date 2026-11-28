#include "real_window_app.hpp"
#include "window_client_process.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>
#include <combaseapi.h>
#include <UIAutomationCore.h>
#include <UIAutomationClient.h>

#include <cstdio>
#include <cstdlib>
#include <cwchar>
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
    }
    catch (const std::exception &error)
    {
        std::fprintf(stderr, "client creation failed: %s\n", error.what());
        app.request_stop();
        worker.join();
        return EXIT_FAILURE;
    }

    bool found = false;
    IUIAutomation *automation = nullptr;
    IUIAutomationElement *root = nullptr;
    IUIAutomationTextPattern *pattern = nullptr;
    IUIAutomationTextRange *range = nullptr;
    BSTR text = nullptr;

    if (SUCCEEDED(::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)) &&
        SUCCEEDED(::CoCreateInstance(CLSID_CUIAutomation, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&automation))) &&
        SUCCEEDED(automation->ElementFromHandle(app.window_handle(), &root)) &&
        SUCCEEDED(root->GetCurrentPatternAs(UIA_TextPatternId, IID_PPV_ARGS(&pattern))) &&
        SUCCEEDED(pattern->get_DocumentRange(&range)) && SUCCEEDED(range->GetText(-1, &text)) && text != nullptr &&
        std::wcsstr(text, L"UIA-HELLO") != nullptr)
    {
        found = true;
    }

    if (text != nullptr)
    {
        ::SysFreeString(text);
    }
    if (range != nullptr)
    {
        range->Release();
    }
    if (pattern != nullptr)
    {
        pattern->Release();
    }
    if (root != nullptr)
    {
        root->Release();
    }
    if (automation != nullptr)
    {
        automation->Release();
    }

    app.request_stop();
    worker.join();

    if (!found)
    {
        std::fprintf(stderr, "in-process UIA text missing\n");
        return EXIT_FAILURE;
    }

    std::printf("real window app UIA smoke passed\n");
    return EXIT_SUCCESS;
}
