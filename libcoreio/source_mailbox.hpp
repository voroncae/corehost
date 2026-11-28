#pragma once

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/srwlock.hpp"

#include "deque.hpp"

#include <mutex>
#include <utility>

namespace corehost::coreio
{

// One-message rendezvous queue for a single producer and a single consumer.
// The OS queue/pipe/ConDrv remains the real buffer; this mailbox only holds
// one event so a slow consumer cannot grow application queues.
template <typename T>
class source_mailbox final
{
  public:
    source_mailbox() : ready_{win32::create_tag, true, false}, space_{win32::create_tag, false, false}
    {
    }

    source_mailbox(const source_mailbox &) = delete;
    source_mailbox &operator=(const source_mailbox &) = delete;

    [[nodiscard]] bool try_push(T &&value)
    {
        std::unique_lock<win32::srwlock> lock{lock_};
        if (!slot_.empty())
        {
            return false;
        }
        slot_.push_back(std::move(value));
        ready_.set();
        return true;
    }

    [[nodiscard]] bool try_pop(T &output)
    {
        std::unique_lock<win32::srwlock> lock{lock_};
        if (slot_.empty())
        {
            return false;
        }
        output = std::move(slot_.front());
        slot_.pop_front();
        if (slot_.empty())
        {
            ready_.reset();
        }
        space_.set();
        return true;
    }

    [[nodiscard]] bool empty() const
    {
        std::unique_lock<win32::srwlock> lock{lock_};
        return slot_.empty();
    }

    [[nodiscard]] win32::handle_view ready_event() const noexcept
    {
        return ready_.view();
    }

    [[nodiscard]] win32::handle_view space_event() const noexcept
    {
        return space_.view();
    }

  private:
    mutable win32::srwlock lock_;
    bizwen::deque<T> slot_;
    win32::event ready_;
    win32::event space_;
};

} // namespace corehost::coreio