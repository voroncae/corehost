#include "conpty_app.hpp"

#include <cstdio>
#include <cstdlib>
#include <thread>

#include <Windows.h>

namespace
{
class fake_transport final
{
  public:
    corehost::coreio::read_io_result read(::CD_IO_COMPLETE *, corehost::coreio::io_msg &message)
    {
        if (sent_)
        {
            return corehost::coreio::read_io_result::disconnected;
        }
        sent_ = true;
        message.descriptor.Function = CONSOLE_IO_RAW_READ;
        message.descriptor.OutputSize = sizeof(message.body);
        return corehost::coreio::read_io_result::got_message;
    }

    void wait() noexcept
    {
    }

  private:
    bool sent_{};
};
} // namespace

int main()
{
    HANDLE input_read = nullptr;
    HANDLE input_write = nullptr;
    HANDLE output_read = nullptr;
    HANDLE output_write = nullptr;
    HANDLE signal_read = nullptr;
    HANDLE signal_write = nullptr;
    if (::CreatePipe(&input_read, &input_write, nullptr, 0) == FALSE ||
        ::CreatePipe(&output_read, &output_write, nullptr, 0) == FALSE ||
        ::CreatePipe(&signal_read, &signal_write, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    fake_transport transport;
    corehost::conpty::conpty_app<fake_transport> app{transport, win32::handle_view{input_read},
                                                      win32::handle_view{output_write},
                                                      win32::handle_view{signal_read}, win32::handle_view{}, 20, 2};
    const char input[] = "A";
    DWORD written = 0;
    if (::WriteFile(input_write, input, 1, &written, nullptr) == FALSE || written != 1)
    {
        std::fprintf(stderr, "input write failed\n");
        return EXIT_FAILURE;
    }

    std::thread worker{[&app] { app.run(); }};

    char output[64]{};
    DWORD read = 0;
    if (::ReadFile(output_read, output, sizeof(output), &read, nullptr) == FALSE || read == 0)
    {
        std::fprintf(stderr, "app output missing\n");
        return EXIT_FAILURE;
    }

    app.request_stop();
    worker.join();
    ::CloseHandle(input_read);
    ::CloseHandle(input_write);
    ::CloseHandle(output_read);
    ::CloseHandle(output_write);
    ::CloseHandle(signal_read);
    ::CloseHandle(signal_write);
    std::printf("conpty app test passed\n");
    return EXIT_SUCCESS;
}