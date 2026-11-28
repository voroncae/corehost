#include "console.hpp"
#include "config.hpp"
#include "renderer_view.hpp"
#include "renderer_view_worker.hpp"

#include "win32/event.hpp"

#include <cstdio>
#include <utility>

void force_view_worker(corehost::window::renderer_view_worker &worker, HWND window)
{
    worker.start(window);
    worker.stop();
}

int main()
{
    corehost::window::console console{80, 25};
    auto view = corehost::window::capture_renderer_view(console);
    corehost::window::config config{};
    win32::event damage{win32::create_tag, false, false};
    corehost::window::renderer_view_worker worker{config, damage.view()};
    worker.submit(std::move(view));
    std::printf("renderer view worker test passed\n");
    return 0;
}
