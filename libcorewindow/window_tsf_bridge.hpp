#pragma once

#include "real_window_source.hpp"

#include "win32/handle.hpp"

#include <Windows.h>

#include <string>
#include <string_view>

namespace corehost::window
{

// Connects real-window TSF events to a kernel-side input feed. The feed is a
// template parameter so this module does not depend on libcorepty; the app
// instantiates it with console_kernel_ingress.
template <typename InputFeed>
class window_tsf_bridge final
{
  public:
    window_tsf_bridge(real_window_source &source, InputFeed &input) noexcept : source_{source}, input_{input}
    {
    }

    window_tsf_bridge(const window_tsf_bridge &) = delete;
    window_tsf_bridge &operator=(const window_tsf_bridge &) = delete;

    void handle(window_input_event event)
    {
        switch (event.type)
        {
        case window_input_event::kind::commit:
            if (!event.text.empty())
            {
                input_.feed_input(std::u16string_view{event.text.data(), event.text.size()});
            }
            composition_.clear();
            break;
        case window_input_event::kind::composition:
            composition_.assign(event.text.begin(), event.text.end());
            break;
        default:
            break;
        }
    }

    void set_candidate_caret(RECT caret) noexcept
    {
        source_.set_caret_rect(caret);
    }

    [[nodiscard]] std::u16string_view composition() const noexcept
    {
        return std::u16string_view{composition_.data(), composition_.size()};
    }

  private:
    real_window_source &source_;
    InputFeed &input_;
    utility::raw_u16buffer composition_;
};

} // namespace corehost::window