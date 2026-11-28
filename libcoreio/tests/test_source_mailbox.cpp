#include "source_mailbox.hpp"

#include <cstdio>
#include <cstdlib>
#include <type_traits>

int main()
{
    static_assert(!std::is_polymorphic_v<corehost::coreio::source_mailbox<int>>);

    corehost::coreio::source_mailbox<int> mailbox;
    if (::WaitForSingleObject(mailbox.ready_event().get(), 0) != WAIT_TIMEOUT)
    {
        std::fprintf(stderr, "mailbox initially ready\n");
        return EXIT_FAILURE;
    }

    if (!mailbox.try_push(1) || mailbox.try_push(2))
    {
        std::fprintf(stderr, "mailbox single-slot invariant failed\n");
        return EXIT_FAILURE;
    }
    if (::WaitForSingleObject(mailbox.ready_event().get(), 0) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "mailbox ready event not set\n");
        return EXIT_FAILURE;
    }

    int value = 0;
    if (!mailbox.try_pop(value) || value != 1)
    {
        std::fprintf(stderr, "mailbox pop failed\n");
        return EXIT_FAILURE;
    }
    if (::WaitForSingleObject(mailbox.space_event().get(), 0) != WAIT_OBJECT_0)
    {
        std::fprintf(stderr, "mailbox space event not set\n");
        return EXIT_FAILURE;
    }
    if (::WaitForSingleObject(mailbox.ready_event().get(), 0) != WAIT_TIMEOUT)
    {
        std::fprintf(stderr, "mailbox ready event not reset\n");
        return EXIT_FAILURE;
    }

    if (!mailbox.try_push(3) || !mailbox.try_pop(value) || value != 3 || !mailbox.empty())
    {
        std::fprintf(stderr, "mailbox reuse failed\n");
        return EXIT_FAILURE;
    }

    std::printf("source mailbox test passed\n");
    return EXIT_SUCCESS;
}