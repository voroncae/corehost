#include "config.hpp"
#include "console_kernel.hpp"
#include "real_window_source.hpp"
#include "renderer_view.hpp"
#include "renderer_view_worker.hpp"

#include "win32/event.hpp"

#include <Windows.h>

#include <cstdio>

int main()
{
    corehost::console::console_kernel kernel{40, 10};
    (void)kernel.api().write_text(u"kernel view");
    auto view = corehost::window::capture_renderer_view(kernel, u"", true);

    corehost::window::real_window_source source{320, 200};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return 1;
    }

    corehost::window::config config{};
    win32::event damage{win32::create_tag, false, false};
    corehost::window::renderer_view_worker worker{config, damage.view()};
    worker.submit(std::move(view));
    worker.start(source.handle());
    ::Sleep(200);
    worker.stop();
    source.stop_and_join();
    std::printf("kernel renderer smoke passed\n");
    return 0;
}