#include "real_window_source.hpp"
#include "window_tsf_input.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::window::real_window_source source{100, 100};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    corehost::window::window_tsf_input tsf{source.handle(), 2, false};
    corehost::window::window_tsf_input::event event;
    if (tsf.try_pop(event))
    {
        std::fprintf(stderr, "disabled TSF emitted event\n");
        return EXIT_FAILURE;
    }

    source.stop_and_join();
    std::printf("window tsf disabled smoke passed\n");
    return EXIT_SUCCESS;
}