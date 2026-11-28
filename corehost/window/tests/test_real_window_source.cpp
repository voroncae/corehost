#include "real_window_source.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

int main()
{
    corehost::window::real_window_source source{100, 100};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "real window source create failed\n");
        return EXIT_FAILURE;
    }

    if (::PostMessageW(source.handle(), WM_CHAR, 'A', 0) == FALSE)
    {
        std::fprintf(stderr, "real window post failed\n");
        return EXIT_FAILURE;
    }

    if (::WaitForSingleObject(source.ready_event().get(), 2000) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "real window event missing\n");
        return EXIT_FAILURE;
    }

    corehost::window::window_input_event event;
    if (!source.try_pop(event) || event.type != corehost::window::window_input_event::kind::text ||
        event.character != u'A')
    {
        std::fprintf(stderr, "real window text event mismatch\n");
        return EXIT_FAILURE;
    }

    (void)::PostMessageW(source.handle(), WM_CLOSE, 0, 0);
    source.stop_and_join();
    std::printf("real window source test passed\n");
    return EXIT_SUCCESS;
}