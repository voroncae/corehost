#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::console::console_kernel kernel{20, 2};
    corehost::console::console_kernel_ingress ingress{kernel};

    ingress.feed_input(u"a");
    if (kernel.input().record_count() == 0)
    {
        std::fprintf(stderr, "input was not queued\n");
        return EXIT_FAILURE;
    }

    ingress.apply_resize(10, 3);
    if (kernel.state().width() != 10 || kernel.state().height() != 3 || kernel.screen().width() != 10 ||
        kernel.screen().height() != 3)
    {
        std::fprintf(stderr, "resize ingress failed\n");
        return EXIT_FAILURE;
    }

    ingress.clear();
    const char raw[] = "XY";
    ingress.write_raw(std::span<const char>{raw, 2});
    if (kernel.screen().at(0, 0).primary() != u'X' || kernel.screen().at(1, 0).primary() != u'Y')
    {
        std::fprintf(stderr, "raw write ingress failed\n");
        return EXIT_FAILURE;
    }

    ingress.clear();
    if (kernel.state().cursor().x != 0 || kernel.state().cursor().y != 0)
    {
        std::fprintf(stderr, "clear ingress failed\n");
        return EXIT_FAILURE;
    }

    std::printf("console kernel ingress test passed\n");
    return EXIT_SUCCESS;
}
