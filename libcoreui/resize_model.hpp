#pragma once

#include <cstddef>

namespace corehost::window
{

// Renderer-independent viewport size state. Window resize must not be performed
// by the render thread; it updates this model, then a new renderer_view is
// published with the new dimensions.
class resize_model final
{
  public:
    void set_viewport(std::size_t columns, std::size_t rows) noexcept
    {
        columns_ = columns;
        rows_ = rows;
    }

    void set_cell_metrics(float width, float height) noexcept
    {
        cell_width_ = width;
        cell_height_ = height;
    }

    [[nodiscard]] std::size_t columns() const noexcept
    {
        return columns_;
    }

    [[nodiscard]] std::size_t rows() const noexcept
    {
        return rows_;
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
    std::size_t columns_{};
    std::size_t rows_{};
    float cell_width_{1.0f};
    float cell_height_{1.0f};
};

} // namespace corehost::window