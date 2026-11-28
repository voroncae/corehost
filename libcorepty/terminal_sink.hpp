#pragma once

#include "console_output.hpp"
#include "render_state.hpp"
#include "terminal_writer.hpp"

namespace corehost::conptyio
{

// ConPTY output sink. It consumes a neutral console_output view on the kernel
// thread and serializes it into the existing terminal_writer buffer. The
// writer is still owned by the caller; this class does not define a second
// console or session.
class terminal_sink final
{
  public:
    explicit terminal_sink(terminal_writer &writer) noexcept : writer_{writer}
    {
    }

    terminal_sink(const terminal_sink &) = delete;
    terminal_sink &operator=(const terminal_sink &) = delete;

    void publish(const console::console_output &output)
    {
        const auto snapshot = corepty::render_snapshot::from_flags(
            output.scroll_lines, output.alternate_changed, output.viewport_changed, output.damage,
            output.cursor_changed, output.cursor_visibility_changed, output.cursor_shape_changed);
        corepty::render_snapshot_frame(snapshot, *output.screen, *output.state, writer_.buffer());
        writer_.flush();
    }

    void wait_for_space() noexcept
    {
    }

  private:
    terminal_writer &writer_;
};

} // namespace corehost::conptyio