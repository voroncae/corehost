#pragma once

#include "console_api.hpp"
#include "console_output.hpp"
#include "console_state.hpp"
#include "input.hpp"
#include "process_registry.hpp"
#include "screen_buffer.hpp"

#include <cstddef>

namespace corehost::console
{

// Mode-neutral owner of console state. It deliberately knows nothing about
// HWNDs, ConDrv, ConPTY handles, rendering, or terminal serialization.
class console_kernel final
{
  public:
    console_kernel(std::size_t width, std::size_t height, std::size_t scrollback_lines = 3000,
                   coreio::input_payload_reader *payload = nullptr)
        : screen_{width, height, scrollback_lines}, state_{width, height}, input_{},
          processes_{}, api_{screen_, state_, &input_, 0, &processes_, payload}
    {
    }

    console_kernel(const console_kernel &) = delete;
    console_kernel &operator=(const console_kernel &) = delete;

    [[nodiscard]] screen::screen_buffer &screen() noexcept
    {
        return screen_;
    }

    [[nodiscard]] const screen::screen_buffer &screen() const noexcept
    {
        return screen_;
    }

    [[nodiscard]] screen::console_state &state() noexcept
    {
        return state_;
    }

    [[nodiscard]] const screen::console_state &state() const noexcept
    {
        return state_;
    }

    [[nodiscard]] consoleinput::input_queue &input() noexcept
    {
        return input_;
    }

    [[nodiscard]] coreio::process_registry &processes() noexcept
    {
        return processes_;
    }

    [[nodiscard]] consoleapi::console_api &api() noexcept
    {
        return api_;
    }

    [[nodiscard]] console_output take_output() noexcept
    {
        console_output output;
        output.screen = &screen_;
        output.state = &state_;
        output.scroll_lines = screen_.take_scroll_up();
        output.alternate_changed = state_.alternate_changed;
        state_.alternate_changed = false;
        output.viewport_changed = state_.take_viewport_changed();
        output.damage = screen_.has_damage();
        output.cursor_changed = state_.take_cursor_changed();
        output.cursor_visibility_changed = state_.take_cursor_visibility_changed();
        output.cursor_shape_changed = state_.take_cursor_shape_changed();
        return output;
    }

  private:
    screen::screen_buffer screen_;
    screen::console_state state_;
    consoleinput::input_queue input_;
    coreio::process_registry processes_;
    consoleapi::console_api api_;
};

} // namespace corehost::console