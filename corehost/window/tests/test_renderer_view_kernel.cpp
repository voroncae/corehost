#include "console_kernel.hpp"
#include "renderer_view.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::console::console_kernel kernel{20, 2};
    (void)kernel.api().write_text(u"AB");
    kernel.state().set_selection(0, 0, 1, 0);
    std::fprintf(stderr, "before capture\n");
    const auto view = corehost::window::capture_renderer_view(kernel, u"ni", true);
    std::fprintf(stderr, "after capture\n");
    if (view.width != 20 || view.rows[0].cells[0].value.primary() != u'A' ||
        view.rows[0].cells[1].value.primary() != u'B' || view.composition_ != u"ni" || !view.focused_ ||
        !view.selection().active)
    {
        std::fprintf(stderr, "kernel renderer view failed\n");
        return EXIT_FAILURE;
    }
    std::printf("kernel renderer view passed\n");
    return EXIT_SUCCESS;
}
