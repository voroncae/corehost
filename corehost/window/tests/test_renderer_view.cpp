#include "console.hpp"
#include "renderer_view.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::window::console source{20, 2};
    (void)source.buffer().write_scalar(0, 0, u'A', corehost::screen::cell_style{});
    source.state().title = u"title";
    source.set_selection(0, 0, 1, 0);
    source.set_focused(true);
    source.set_cell_metrics(8.0f, 16.0f);

    const auto view = corehost::window::capture_renderer_view(source);
    if (view.width != 20 || view.height != 2 || view.rows.size() != 2 || view.rows[0].cells.size() != 20 ||
        view.rows[0].cells[0].value.primary() != u'A')
    {
        std::fprintf(stderr, "renderer view cells failed\n");
        return EXIT_FAILURE;
    }

    if (view.title != u"title" || !view.selection().active || !view.has_focus() || view.cell_width() != 8.0f ||
        view.cell_height() != 16.0f)
    {
        std::fprintf(stderr, "renderer view state failed\n");
        return EXIT_FAILURE;
    }

    if (!view.selection_contains(0, 0) || view.selection_contains(2, 0))
    {
        std::fprintf(stderr, "renderer view selection helper failed\n");
        return EXIT_FAILURE;
    }

    std::printf("renderer view test passed\n");
    return EXIT_SUCCESS;
}
