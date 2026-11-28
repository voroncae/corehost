#include "window_snapshot_sink.hpp"

#include "console_kernel.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::console::console_kernel kernel{20, 2};
    (void)kernel.api().write_text(u"AB");
    kernel.state().set_selection(0, 0, 1, 0);

    corehost::window::window_snapshot_sink sink;
    sink.publish(kernel.take_output());

    corehost::window::window_snapshot snapshot;
    if (!sink.try_pop(snapshot) || snapshot.width != 20 || snapshot.height != 2 || snapshot.rows.empty())
    {
        std::fprintf(stderr, "snapshot missing\n");
        return EXIT_FAILURE;
    }

    if (snapshot.rows[0].cells.size() < 2 || snapshot.rows[0].cells[0].value.primary() != u'A' ||
        snapshot.rows[0].cells[1].value.primary() != u'B')
    {
        std::fprintf(stderr, "snapshot cell mismatch\n");
        return EXIT_FAILURE;
    }

    if (snapshot.cursor.x != 2 || !snapshot.selection.active || snapshot.selection.caret_x != 1)
    {
        std::fprintf(stderr, "snapshot cursor/selection mismatch\n");
        return EXIT_FAILURE;
    }

    (void)kernel.api().write_text(u"C");
    sink.publish(kernel.take_output());
    if (!sink.try_pop(snapshot) || snapshot.sequence < 2 || snapshot.rows.empty())
    {
        std::fprintf(stderr, "incremental snapshot missing\n");
        return EXIT_FAILURE;
    }

    std::printf("window snapshot sink test passed\n");
    return EXIT_SUCCESS;
}