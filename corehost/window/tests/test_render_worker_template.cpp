#include "console.hpp"
#include "config.hpp"
#include "render_worker.hpp"

#include "win32/event.hpp"
#include "win32/srwlock.hpp"

#include <cstdio>

int main()
{
    corehost::window::console console{80, 25};
    win32::srwlock mutex;
    corehost::window::config config{};
    win32::event damage{win32::create_tag, false, false};

    corehost::window::render_worker<corehost::window::console> worker{console, mutex, config, damage.view()};
    std::printf("render worker template test passed\n");
    return 0;
}