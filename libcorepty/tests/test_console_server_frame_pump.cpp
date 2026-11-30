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

    win32::event done2{win32::create_tag, false, false};
    corehost::coreio::io_msg console_message{};
    console_message.descriptor.Function = CONSOLE_IO_USER_DEFINED;
    console_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    console_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *console_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(console_message.body);
    console_header->ApiNumber = ConsolepReadConsole;
    auto *console_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(console_message.body + sizeof(CONSOLE_MSG_HEADER));
    console_request->Unicode = TRUE;
    frame console_pending{&console_message, done2.view()};

    pump.handle(console_pending);
    if (!pump.pending())
    {
        std::fprintf(stderr, "console read frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel.input().push(corehost::consoleinput::input_event{
        corehost::consoleinput::input_event_type::key,
        corehost::consoleinput::key_event{u'\r'},
    });
    if (!pump.complete_pending() || console_message.complete.IoStatus.Status != 0 ||
        console_request->NumBytes != 2 * sizeof(char16_t) ||
        *reinterpret_cast<const char16_t *>(console_message.body + sizeof(CONSOLE_MSG_HEADER) +
                                            sizeof(CONSOLE_READCONSOLE_MSG)) != u'\r')
    {
        std::fprintf(stderr, "console pending read completion failed: status=%08x bytes=%u body=%04x pending=%d\n",
                     static_cast<unsigned>(console_message.complete.IoStatus.Status),
                     static_cast<unsigned>(console_request->NumBytes), static_cast<unsigned>(console_message.body[0]),
                     pump.pending() ? 1 : 0);
        return EXIT_FAILURE;
    }

    if (::WaitForSingleObject(done2.get(), 0) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "console frame done was not signaled\n");
        return EXIT_FAILURE;
    }

    win32::event done3{win32::create_tag, false, false};
    corehost::coreio::io_msg cancel_message{};
    cancel_message.descriptor.Function = CONSOLE_IO_USER_DEFINED;
    cancel_message.descriptor.InputSize = sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG);
    cancel_message.descriptor.OutputSize =
        sizeof(CONSOLE_MSG_HEADER) + sizeof(CONSOLE_READCONSOLE_MSG) + sizeof(char16_t);
    auto *cancel_header = reinterpret_cast<CONSOLE_MSG_HEADER *>(cancel_message.body);
    cancel_header->ApiNumber = ConsolepReadConsole;
    auto *cancel_request =
        reinterpret_cast<CONSOLE_READCONSOLE_MSG *>(cancel_message.body + sizeof(CONSOLE_MSG_HEADER));
    cancel_request->Unicode = TRUE;
    frame cancel_pending{&cancel_message, done3.view()};
    pump.handle(cancel_pending);
    if (!pump.cancel_pending_api() ||
        cancel_message.complete.IoStatus.Status != corehost::coreio::error::status_alerted)
    {
        std::fprintf(stderr, "console pending cancel failed\n");
        return EXIT_FAILURE;
    }
    if (::WaitForSingleObject(done3.get(), 0) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "cancel frame done was not signaled\n");
        return EXIT_FAILURE;
    }

    std::printf("console server frame pump test passed\n");
    return EXIT_SUCCESS;
}
