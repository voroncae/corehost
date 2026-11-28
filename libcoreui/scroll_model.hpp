#pragma once

#include <algorithm>
#include <cstddef>

namespace corehost::window
{

// Renderer-independent scroll state. The renderer must not own console scroll
// offsets; this model is updated by the UI/window layer and read by render.
class scroll_model final
{
  public:
    void set_history_size(std::size_t lines) noexcept
    {
        history_size_ = lines;
        clamp();
    }

    void set_scroll_row_height(float height) noexcept
    {
        row_height_ = height > 0.0f ? height : 1.0f;
        clamp();
    }

    void set_cell_metrics(float width, float height) noexcept
    {
        cell_width_ = width;
        cell_height_ = height;
    }

    void scroll_by_pixels(double pixels) noexcept
    {
        pixels_ += pixels;
        clamp();
    }

    void set_scroll_pixels(double pixels) noexcept
    {
        pixels_ = pixels;
        clamp();
    }

    [[nodiscard]] double scroll_pixels() const noexcept
    {
        return pixels_;
    }

    [[nodiscard]] std::size_t scroll_offset() const noexcept
    {
        return static_cast<std::size_t>(pixels_ / row_height_);
    }

    [[nodiscard]] std::size_t history_size() const noexcept
    {
        return history_size_;
    }

    [[nodiscard]] float scroll_row_height() const noexcept
    {
        return row_height_;
    }

    [[nodiscard]] float cell_width() const noexcept
    {
        return cell_width_;
    }

    [[nodiscard]] float cell_height() const noexcept
    {
        return cell_height_;
    }

  private:
    void clamp() noexcept
    {
        const auto maximum = static_cast<double>(history_size_) * static_cast<double>(row_height_);
        pixels_ = std::clamp(pixels_, 0.0, maximum);
    }

    std::size_t history_size_{};
    double pixels_{};
    float row_height_{1.0f};
    float cell_width_{1.0f};
    float cell_height_{1.0f};
};

} // namespace corehost::window