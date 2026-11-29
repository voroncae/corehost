#include "console_kernel.hpp"
#include "render_state.hpp"
#include "terminal_sink.hpp"
#include "terminal_writer.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>
#include <span>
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
        bytes.append_range(std::span{buffer, static_cast<std::size_t>(read)});
    }
    return bytes;
}

[[nodiscard]] std::vector<char> old_output()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        return {};
    }

    corehost::screen::screen_buffer screen{20, 2};
    corehost::screen::console_state state{20, 2};
    state.measurement = corehost::screen::text_measurement::graphemes;
    state.ambiguous_is_wide = true;
    corehost::consoleapi::console_api api{screen, state};
    if (!api.write_text(u"AB"))
    {
        return {};
    }

    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::corepty::render_pending_screen(screen, state, writer.buffer());
    writer.flush();
    ::CloseHandle(write_pipe);
    write_pipe = nullptr;
    auto bytes = read_all(read_pipe);
    ::CloseHandle(read_pipe);
    return bytes;
}

[[nodiscard]] std::vector<char> new_output()
{
    HANDLE read_pipe = nullptr;
    HANDLE write_pipe = nullptr;
    if (::CreatePipe(&read_pipe, &write_pipe, nullptr, 0) == FALSE)
    {
        return {};
    }

    corehost::console::console_kernel kernel{20, 2};
    kernel.state().measurement = corehost::screen::text_measurement::graphemes;
    kernel.state().ambiguous_is_wide = true;
    if (!kernel.api().write_text(u"AB"))
    {
        return {};
    }

    corehost::conptyio::terminal_writer writer{win32::handle_view{write_pipe}};
    corehost::conptyio::terminal_sink sink{writer};
    sink.publish(kernel.take_output());
    sink.wait_for_idle();
    ::CloseHandle(write_pipe);
    write_pipe = nullptr;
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
        std::fprintf(stderr, "output mismatch old=%zu new=%zu\n", old_bytes.size(), new_bytes.size());
        return EXIT_FAILURE;
    }

    std::printf("console output equivalence test passed\n");
    return EXIT_SUCCESS;
}