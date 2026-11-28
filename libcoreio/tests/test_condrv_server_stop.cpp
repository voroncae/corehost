#include "condrv_server_source.hpp"
#include "win32_transport.hpp"

#include "ntapi/condrv.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>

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
    corehost::coreio::condrv_server_source<corehost::coreio::win32_transport> source{transport};
    source.start();
    ::Sleep(100);
    transport_stop.set();
    source.stop_and_join();
    std::printf("condrv server stop passed\n");
    return EXIT_SUCCESS;
}
