#include "console.hpp"
#include "renderer_view.hpp"
#include "renderer_view_source.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::window::console console{20, 2};
    (void)console.buffer().write_scalar(0, 0, u'A', corehost::screen::cell_style{});

    corehost::window::renderer_view_source source;
    source.submit(corehost::window::capture_renderer_view(console));

    corehost::window::renderer_view view{1, 1};
    if (!source.try_pop(view) || view.width != 20 || view.rows[0].cells[0].value.primary() != u'A')
    {
        std::fprintf(stderr, "renderer view source failed\n");
        return EXIT_FAILURE;
    }

    console.state().title = u"latest";
    source.submit(corehost::window::capture_renderer_view(console));
    if (!source.try_pop(view) || view.title != u"latest")
    {
        std::fprintf(stderr, "renderer view source latest failed\n");
        return EXIT_FAILURE;
    }

    std::printf("renderer view source test passed\n");
    return EXIT_SUCCESS;
}