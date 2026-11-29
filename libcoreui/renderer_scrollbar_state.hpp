#pragma once

#include <algorithm>
#include <atomic>
#include <cstddef>

namespace corehost::window
{
// Input and animation state owned by the scrollbar visual. Viewport scrolling
// lives in renderer_scroll_state; this type only decides how the bar looks.
class renderer_scrollbar_state final
{
  public:
    void set_hovered(bool hovered) noexcept
    {
        hovered_ = hovered;
    }

    [[nodiscard]] bool hovered() const noexcept
    {
        return hovered_;
    }

    [[nodiscard]] bool animate_expand(bool reduce_motion, std::size_t frames) noexcept
    {
        const auto target = hovered_ ? 1.0f : 0.0f;
        if (reduce_motion)
        {
            expand_ = target;
            animation_active_ = false;
            return false;
        }
        if (expand_ == target)
        {
            animation_active_ = false;
            return false;
        }
        const auto step = 1.0f / static_cast<float>(std::max<std::size_t>(1, frames));
        expand_ = target > expand_ ? std::min(target, expand_ + step) : std::max(target, expand_ - step);
        animation_active_ = true;
        return true;
    }

    [[nodiscard]] bool animation_active() const noexcept
    {
        return animation_active_;
    }

    [[nodiscard]] float expand() const noexcept
    {
        return expand_;
    }

    void set_arrow_pressed(int arrow) noexcept
    {
        arrow_pressed_.store(arrow, std::memory_order_relaxed);
    }

    [[nodiscard]] int arrow_pressed() const noexcept
    {
        return arrow_pressed_.load(std::memory_order_relaxed);
    }

  private:
    std::atomic<int> arrow_pressed_{-1};
    bool hovered_{};
    bool animation_active_{};
    float expand_{};
};
} // namespace corehost::window
