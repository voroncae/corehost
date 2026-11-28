#pragma once

#include "console_server_ingress.hpp"

#include "win32/handle.hpp"

#include <Windows.h>

namespace corehost::conpty
{

// Bridges one suspended RAW_READ frame to the server source. The source keeps
// the frame alive while it waits for done; this pump owns only the event view.
class console_server_frame_pump final
{
  public:
    explicit console_server_frame_pump(console_server_ingress &ingress) noexcept : ingress_{ingress}
    {
    }

    console_server_frame_pump(const console_server_frame_pump &) = delete;
    console_server_frame_pump &operator=(const console_server_frame_pump &) = delete;

    template <typename Frame>
    void handle(Frame &frame)
    {
        if (ingress_.handle(*frame.message))
        {
            (void)::SetEvent(frame.done.get());
            return;
        }

        pending_done_ = frame.done;
        pending_message_ = frame.message;
        pending_api_ = ingress_.pending_api();
    }

    [[nodiscard]] bool complete_pending()
    {
        if (!pending_done_.valid())
        {
            return false;
        }

        if (pending_api_)
        {
            if (!ingress_.handle(*pending_message_))
            {
                return false;
            }
        }
        else if (!ingress_.complete_pending())
        {
            return false;
        }

        (void)::SetEvent(pending_done_.get());
        pending_done_ = {};
        pending_message_ = nullptr;
        pending_api_ = false;
        return true;
    }

    [[nodiscard]] bool pending() const noexcept
    {
        return pending_done_.valid();
    }

    [[nodiscard]] bool cancel_pending_api()
    {
        if (!pending_done_.valid() || !pending_api_)
        {
            return false;
        }
        if (!ingress_.cancel_api(*pending_message_))
        {
            return false;
        }
        (void)::SetEvent(pending_done_.get());
        pending_done_ = {};
        pending_message_ = nullptr;
        pending_api_ = false;
        return true;
    }

  private:
    console_server_ingress &ingress_;
    win32::handle_view pending_done_;
    coreio::io_msg *pending_message_{};
    bool pending_api_{};
};

} // namespace corehost::conpty