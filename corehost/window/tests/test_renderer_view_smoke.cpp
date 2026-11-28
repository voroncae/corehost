#include "console.hpp"
#include "config.hpp"
#include "real_window_source.hpp"
#include "renderer_view.hpp"
#include "renderer_view_worker.hpp"

#include "win32/event.hpp"

#include <Windows.h>

#include <cstdio>
#include <utility>

int main()
{
    corehost::window::real_window_source source{320, 200};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }

    corehost::window::console console{40, 10};
    (void)console.buffer().write_scalar(0, 0, u'A', corehost::screen::cell_style{});
    corehost::window::config config{};
    win32::event damage{win32::create_tag, false, false};
    corehost::window::renderer_view_worker worker{config, damage.view()};
    worker.submit(corehost::window::capture_renderer_view(console));
    worker.start(source.handle());
    ::Sleep(200);
    worker.stop();
    source.stop_and_join();
    std::printf("renderer view smoke passed\n");
    return 0;
}