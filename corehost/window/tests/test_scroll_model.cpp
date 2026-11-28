#include "scroll_model.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::window::scroll_model model;
    model.set_scroll_row_height(20.0f);
    model.set_history_size(10);
    model.scroll_by_pixels(30.0);
    if (model.scroll_pixels() != 30.0 || model.scroll_offset() != 1)
    {
        std::fprintf(stderr, "scroll model basic failed\n");
        return EXIT_FAILURE;
    }

    model.scroll_by_pixels(1000.0);
    if (model.scroll_pixels() != 200.0 || model.scroll_offset() != 10)
    {
        std::fprintf(stderr, "scroll model clamp failed\n");
        return EXIT_FAILURE;
    }

    model.set_cell_metrics(8.0f, 16.0f);
    if (model.cell_width() != 8.0f || model.cell_height() != 16.0f)
    {
        std::fprintf(stderr, "scroll model metrics failed\n");
        return EXIT_FAILURE;
    }

    std::printf("scroll model test passed\n");
    return EXIT_SUCCESS;
}