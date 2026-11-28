#include "condrv_server_source.hpp"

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
        message.descriptor.Function = 0x1234;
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
    source.start();

    corehost::coreio::condrv_server_source<fake_transport>::frame frame;
    if (::WaitForSingleObject(source.ready_event().get(), 2000) != WAIT_OBJECT_0 || !source.try_pop(frame))
    {
        std::fprintf(stderr, "condrv frame missing\n");
        return EXIT_FAILURE;
    }

    if (frame.message == nullptr || frame.message->descriptor.Function != 0x1234 || frame.done.get() == nullptr)
    {
        std::fprintf(stderr, "condrv frame mismatch\n");
        return EXIT_FAILURE;
    }

    if (::SetEvent(frame.done.get()) == FALSE)
    {
        std::fprintf(stderr, "condrv completion not set\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    if (::WaitForSingleObject(source.stopped_event().get(), 0) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "condrv source did not report stop\n");
        return EXIT_FAILURE;
    }

    std::printf("condrv server source test passed\n");
    return EXIT_SUCCESS;
}
