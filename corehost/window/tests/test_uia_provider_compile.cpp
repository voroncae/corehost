#include "console.hpp"
#include "renderer_view.hpp"
#include "uia_provider.hpp"

#include "win32/srwlock.hpp"

#include <Windows.h>

#include <cstdio>

int main()
{
    corehost::window::console console{20, 2};
    auto view = corehost::window::capture_renderer_view(console);
    win32::srwlock mutex;
    auto provider = winrt::make<corehost::window::uia_provider>(nullptr, view, mutex);
    std::printf("uia provider compile test passed\n");
    return 0;
}
