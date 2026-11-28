#pragma once

#include "console_state.hpp"
#include "screen_buffer.hpp"

#include <cstddef>

namespace corehost::console
{

// Neutral view consumed by an output sink on the kernel thread. It references
// live console state only for the duration of publish(); sinks must copy what
// they need before returning.
struct console_output
{
    screen::screen_buffer *screen{};
    screen::console_state *state{};
    std::size_t scroll_lines{};
    bool alternate_changed{};
    bool viewport_changed{};
    bool damage{};
    bool cursor_changed{};
    bool cursor_visibility_changed{};
    bool cursor_shape_changed{};
};

} // namespace corehost::console