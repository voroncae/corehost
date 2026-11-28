#include "resize_model.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::window::resize_model model;
    model.set_viewport(80, 25);
    model.set_cell_metrics(8.0f, 16.0f);
    if (model.columns() != 80 || model.rows() != 25 || model.cell_width() != 8.0f || model.cell_height() != 16.0f)
    {
        std::fprintf(stderr, "resize model failed\n");
        return EXIT_FAILURE;
    }

    std::printf("resize model test passed\n");
    return EXIT_SUCCESS;
}