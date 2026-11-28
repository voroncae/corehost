#include "pty_signal_source.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <Windows.h>

namespace
{
[[nodiscard]] bool wait_ready(const corehost::conptyio::pty_signal_source &source)
{
    return ::WaitForSingleObject(source.ready_event().get(), 2000) == WAIT_OBJECT_0;
}

[[nodiscard]] bool write_all(HANDLE pipe, const void *data, DWORD size)
{
    DWORD written = 0;
    return ::WriteFile(pipe, data, size, &written, nullptr) != FALSE && written == size;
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

    corehost::conptyio::pty_signal_source source{win32::handle_view{read_pipe}};
    source.start();

    const std::uint16_t show_id = 1;
    const std::uint16_t visible = 1;
    if (!write_all(write_pipe, &show_id, sizeof(show_id)) || !write_all(write_pipe, &visible, sizeof(visible)))
    {
        std::fprintf(stderr, "show signal write failed\n");
        return EXIT_FAILURE;
    }

    corehost::conptyio::pty_signal_source::message message;
    if (!wait_ready(source) || !source.try_pop(message) || message.eof || message.id != show_id ||
        message.payload_size != sizeof(visible) || std::memcmp(message.payload.data(), &visible, sizeof(visible)) != 0)
    {
        std::fprintf(stderr, "show signal mismatch\n");
        return EXIT_FAILURE;
    }

    const std::uint16_t resize_id = 8;
    const std::uint32_t packed = (3u << 16) | 10u;
    if (!write_all(write_pipe, &resize_id, sizeof(resize_id)) || !write_all(write_pipe, &packed, sizeof(packed)))
    {
        std::fprintf(stderr, "resize signal write failed\n");
        return EXIT_FAILURE;
    }

    if (!wait_ready(source) || !source.try_pop(message) || message.eof || message.id != resize_id ||
        message.payload_size != sizeof(packed) || std::memcmp(message.payload.data(), &packed, sizeof(packed)) != 0)
    {
        std::fprintf(stderr, "resize signal mismatch\n");
        return EXIT_FAILURE;
    }

    ::CloseHandle(write_pipe);
    write_pipe = nullptr;

    if (!wait_ready(source) || !source.try_pop(message) || !message.eof)
    {
        std::fprintf(stderr, "signal eof mismatch\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    ::CloseHandle(read_pipe);
    std::printf("pty signal source test passed\n");
    return EXIT_SUCCESS;
}