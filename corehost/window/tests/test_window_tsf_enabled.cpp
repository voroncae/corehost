#include "real_window_source.hpp"

#include <cstdio>
#include <cstdlib>

#include <Windows.h>

int main()
{
    corehost::window::real_window_source source{100, 100, true};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "TSF window creation failed\n");
        return EXIT_FAILURE;
    }

    source.set_caret_rect(RECT{0, 0, 1, 1});
    (void)::PostMessageW(source.handle(), WM_CLOSE, 0, 0);
    source.stop_and_join();
    std::printf("window tsf enabled smoke passed\n");
    return EXIT_SUCCESS;
}
