#include "terminal_sink.hpp"

#include "console_kernel.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

#include <Windows.h>

int main()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::console::console_kernel kernel{20, 2};
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::conptyio::terminal_sink sink{writer};

    if (!kernel.api().write_text(u"AB"))
    {
        std::fprintf(stderr, "kernel write failed\n");
        return EXIT_FAILURE;
    }

    sink.publish(kernel.take_output());
    sink.wait_for_idle();
    ::CloseHandle(write_pipe);
    write_pipe = nullptr;

    std::string bytes;
    char buffer[256];
    DWORD read = 0;
    while (::ReadFile(read_pipe, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
    {
        bytes.append(buffer, read);
    }

    ::CloseHandle(read_pipe);
    read_pipe = nullptr;
    if (bytes.find('A') == std::string::npos || bytes.find('B') == std::string::npos)
    {
        std::fprintf(stderr, "terminal sink did not serialize text: %s\n", bytes.c_str());
        return EXIT_FAILURE;
    }

    (void)kernel.api().write_text(u"CD");
    sink.publish(kernel.take_output());
    if (::WaitForSingleObject(sink.closed_event().get(), 2000) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "terminal sink close event missing\\n");
        return EXIT_FAILURE;
    }

    std::printf("terminal sink test passed\n");
    return EXIT_SUCCESS;
}