#include "real_window_source.hpp"

#include <Windows.h>

#include <cstdio>
#include <cstdlib>

namespace
{
bool wait_mouse(corehost::window::real_window_source &source, corehost::window::window_input_event &event)
{
    for (int i = 0; i < 100; ++i)
    {
        while (source.try_pop(event))
        {
            if (event.type == corehost::window::window_input_event::kind::mouse)
            {
                return true;
            }
        }
        ::Sleep(5);
    }
    return false;
}
} // namespace

int main()
{
    corehost::window::real_window_source source{200, 100};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    corehost::window::window_input_event event;

    (void)::PostMessageW(source.handle(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(10, 20));
    const bool down = wait_mouse(source, event) && event.mouse_x == 10 && event.mouse_y == 20 && event.button_down;

    (void)::PostMessageW(source.handle(), WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(30, 40));
    const bool move = wait_mouse(source, event) && event.mouse_x == 30 && event.mouse_y == 40 && event.button_down;

    (void)::PostMessageW(source.handle(), WM_LBUTTONUP, 0, MAKELPARAM(50, 60));
    const bool up = wait_mouse(source, event) && event.mouse_x == 50 && event.mouse_y == 60 && !event.button_down;

    source.stop_and_join();
    if (!down || !move || !up)
    {
        std::fprintf(stderr, "mouse events missing\n");
        return EXIT_FAILURE;
    }

    std::printf("real window mouse passed\n");
    return EXIT_SUCCESS;
}
