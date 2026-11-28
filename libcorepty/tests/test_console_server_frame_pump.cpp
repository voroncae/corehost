#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"

#include "win32/event.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

namespace
{
struct frame
{
    corehost::coreio::io_msg *message{};
    win32::handle_view done{};
};
} // namespace

int main()
{
    corehost::console::console_kernel kernel{20, 2};
    kernel.state().input_mode &= ~0x0002;
    corehost::console::console_kernel_ingress kernel_ingress{kernel};
    corehost::conpty::console_connection_ingress connection{win32::handle_view{}, win32::handle_view{},
                                                            win32::handle_view{}, kernel};
    corehost::conpty::console_raw_ingress raw{kernel};
    corehost::conpty::console_server_ingress server{connection, kernel_ingress, raw};
    corehost::conpty::console_server_frame_pump pump{server};

    corehost::coreio::io_msg message{};
    message.descriptor.Function = CONSOLE_IO_RAW_READ;
    message.descriptor.OutputSize = sizeof(message.body);
    win32::event done{win32::create_tag, false, false};
    frame pending{&message, done.view()};

    pump.handle(pending);
    if (!pump.pending())
    {
        std::fprintf(stderr, "raw frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel_ingress.feed_input(u"P");
    if (!pump.complete_pending() || message.complete.IoStatus.Status != 0 ||
        message.complete.IoStatus.Information != 1 || message.body[0] != 'P')
    {
        std::fprintf(stderr, "frame pending completion failed\n");
        return EXIT_FAILURE;
    }

    if (pump.complete_pending() || pump.pending())
    {
        std::fprintf(stderr, "frame pending completed twice\n");
        return EXIT_FAILURE;
    }

    if (::WaitForSingleObject(done.get(), 0) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "frame done was not signaled\n");
        return EXIT_FAILURE;
    }

    std::printf("console server frame pump test passed\n");
    return EXIT_SUCCESS;
}
