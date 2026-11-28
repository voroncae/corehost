#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"

#include <cstdio>
#include <cstdlib>

int main()
{
    corehost::console::console_kernel kernel{80, 25};
    corehost::console::console_kernel_ingress input_ingress{kernel};
    corehost::conpty::console_raw_ingress raw_ingress{kernel};

    char empty[1]{};
    if (raw_ingress.read(std::span<char>{empty, 1}) != 0 || !raw_ingress.read_pending())
    {
        std::fprintf(stderr, "raw pending state failed\n");
        return EXIT_FAILURE;
    }

    input_ingress.feed_input(u"AB");
    char output[8]{};
    const auto count = raw_ingress.read(std::span<char>{output, sizeof(output)});
    if (count != 2 || output[0] != 'A' || output[1] != 'B' || raw_ingress.read_pending())
    {
        std::fprintf(stderr, "raw text read failed\n");
        return EXIT_FAILURE;
    }

    raw_ingress.on_input_eof();
    if (!raw_ingress.eof())
    {
        std::fprintf(stderr, "raw eof state failed\n");
        return EXIT_FAILURE;
    }

    std::printf("console raw ingress test passed\n");
    return EXIT_SUCCESS;
}
