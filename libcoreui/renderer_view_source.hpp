#pragma once

#include "renderer_view.hpp"
#include "source_mailbox.hpp"

#include <utility>

namespace corehost::window
{

// Latest renderer_view handoff. Capacity is one; a slow renderer drops the
// previous frame and always receives the newest view.
class renderer_view_source final
{
  public:
    void submit(renderer_view &&view)
    {
        if (!mailbox_.try_push(std::move(view)))
        {
            renderer_view discarded{1, 1};
            (void)mailbox_.try_pop(discarded);
            (void)mailbox_.try_push(std::move(view));
        }
    }

    [[nodiscard]] bool try_pop(renderer_view &view)
    {
        return mailbox_.try_pop(view);
    }

    [[nodiscard]] win32::handle_view ready_event() const noexcept
    {
        return mailbox_.ready_event();
    }

  private:
    coreio::source_mailbox<renderer_view> mailbox_;
};

} // namespace corehost::window