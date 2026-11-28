#include "condrv_server_source.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"

#include <cstdio>
#include <cstdlib>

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
    fake_transport transport;
    corehost::coreio::condrv_server_source<fake_transport> source{transport};

    corehost::console::console_kernel kernel{20, 2};
    kernel.state().input_mode &= ~0x0002;
    corehost::console::console_kernel_ingress kernel_ingress{kernel};
    corehost::conpty::console_connection_ingress connection{win32::handle_view{}, win32::handle_view{},
                                                            win32::handle_view{}, kernel};
    corehost::conpty::console_raw_ingress raw{kernel};
    corehost::conpty::console_server_ingress server{connection, kernel_ingress, raw};
    corehost::conpty::console_server_frame_pump pump{server};

    source.start();
    decltype(source)::frame frame;
    if (::WaitForSingleObject(source.ready_event().get(), 2000) != WAIT_OBJECT_0 || !source.try_pop(frame))
    {
        std::fprintf(stderr, "frame missing\n");
        return EXIT_FAILURE;
    }

    pump.handle(frame);
    if (!pump.pending())
    {
        std::fprintf(stderr, "raw frame was not suspended\n");
        return EXIT_FAILURE;
    }

    kernel_ingress.feed_input(u"P");
    if (!pump.complete_pending() || frame.message == nullptr || frame.message->complete.IoStatus.Status != 0 ||
        frame.message->complete.IoStatus.Information != 1 || frame.message->body[0] != 'P')
    {
        std::fprintf(stderr, "frame pending completion failed\n");
        return EXIT_FAILURE;
    }

    if (pump.complete_pending() || pump.pending())
    {
        std::fprintf(stderr, "frame pending completed twice\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("console server frame pump test passed\n");
    return EXIT_SUCCESS;
}