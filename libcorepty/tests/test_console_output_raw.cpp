#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "render_state.hpp"
#include "server_session.hpp"
#include "terminal_sink.hpp"
#include "terminal_writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <vector>

#include <Windows.h>

namespace
{
[[nodiscard]] std::vector<char> read_all(HANDLE pipe)
{
    std::vector<char> bytes;
    char buffer[256];
    DWORD read = 0;
    while (::ReadFile(pipe, buffer, sizeof(buffer), &read, nullptr) != FALSE && read != 0)
    {
        bytes.insert(bytes.end(), buffer, buffer + read);
    }
    return bytes;
}

[[nodiscard]] std::vector<char> old_output()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
        return {};

    corehost::screen::screen_buffer screen{20, 2};
    corehost::screen::console_state state{20, 2};
    corehost::consoleinput::input_queue input;
    state.measurement = corehost::screen::text_measurement::graphemes;
    state.ambiguous_is_wide = true;
    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::corepty::server_session session{screen, state, input, 0, {}, &writer};
    session.write_raw(std::span<const char>{"AB", 2});
    corehost::corepty::render_pending_screen(screen, state, writer.buffer());
    writer.flush();
    ::CloseHandle(write_pipe);
    auto bytes = read_all(read_pipe);
    ::CloseHandle(read_pipe);
    return bytes;
}

[[nodiscard]] std::vector<char> new_output()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
        return {};

    corehost::console::console_kernel kernel{20, 2};
    corehost::console::console_kernel_ingress ingress{kernel};
    ingress.write_raw(std::span<const char>{"AB", 2});

    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::conptyio::terminal_sink sink{writer};
    sink.publish(kernel.take_output());
    sink.wait_for_idle();
    ::CloseHandle(write_pipe);
    auto bytes = read_all(read_pipe);
    ::CloseHandle(read_pipe);
    return bytes;
}
} // namespace

int main()
{
    const auto old_bytes = old_output();
    const auto new_bytes = new_output();
    if (old_bytes != new_bytes)
    {
        std::fprintf(stderr, "raw output mismatch old=%zu new=%zu\n", old_bytes.size(), new_bytes.size());
        return EXIT_FAILURE;
    }
    std::printf("raw output equivalence passed\n");
    return EXIT_SUCCESS;
}