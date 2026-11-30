#include "pty_input_source.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

namespace
{
[[nodiscard]] bool wait_ready(const corehost::conptyio::pty_input_source &source)
{
    return ::WaitForSingleObject(source.ready_event().get(), 2000) == WAIT_OBJECT_0;
}
} // namespace

int main()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        std::fprintf(stderr, "CreatePipe failed\n");
        return EXIT_FAILURE;
    }

    corehost::conptyio::pty_input_source source{win32::handle_view{read_pipe}};
    source.start();

    const char input[] = "abc";
    DWORD written = 0;
    if (::WriteFile(write_pipe, input, sizeof(input) - 1, &written, nullptr) == FALSE || written != sizeof(input) - 1)
    {
        std::fprintf(stderr, "WriteFile failed\n");
        return EXIT_FAILURE;
    }

    corehost::conptyio::pty_input_source::batch batch;
    if (!wait_ready(source) || !source.try_pop(batch) || batch.eof ||
        std::u16string_view{batch.text.data(), batch.text.size()} != u"abc")
    {
        std::fprintf(stderr, "input batch mismatch\n");
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    write_pipe = nullptr;

    if (!wait_ready(source) || !source.try_pop(batch) || !batch.eof)
    {
        std::fprintf(stderr, "input eof mismatch\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    ::CloseHandle(read_pipe);
    std::printf("pty input source test passed\n");
    return EXIT_SUCCESS;
}