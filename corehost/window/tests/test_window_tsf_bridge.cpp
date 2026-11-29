#include "real_window_source.hpp"
#include "window_tsf_bridge.hpp"

#include <cstdio>
#include <cstdlib>
#include <string>

struct feed final
{
    std::u16string text;

    void feed_input(std::u16string_view value)
    {
        text.assign(value);
    }
};

int main()
{
    corehost::window::real_window_source source{100, 100, false};
    source.start();
    if (source.handle() == nullptr)
    {
        std::fprintf(stderr, "window creation failed\n");
        return EXIT_FAILURE;
    }

    feed input;
    corehost::window::window_tsf_bridge bridge{source, input};

    corehost::window::window_input_event composition;
    composition.type = corehost::window::window_input_event::kind::composition;
    composition.text.assign({u'n', u'i'});
    bridge.handle(std::move(composition));
    if (bridge.composition() != u"ni")
    {
        std::fprintf(stderr, "composition mismatch\n");
        return EXIT_FAILURE;
    }

    corehost::window::window_input_event commit;
    commit.type = corehost::window::window_input_event::kind::commit;
    commit.text.assign({u'你'});
    bridge.handle(std::move(commit));
    if (input.text != u"你" || !bridge.composition().empty())
    {
        std::fprintf(stderr, "commit feed mismatch\n");
        return EXIT_FAILURE;
    }

    bridge.set_candidate_caret(RECT{1, 2, 3, 4});
    source.stop_and_join();
    std::printf("window tsf bridge test passed\n");
    return EXIT_SUCCESS;
}