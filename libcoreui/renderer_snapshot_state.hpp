#pragma once

#include "renderer_view.hpp"
#include "renderer_view_source.hpp"

namespace corehost::window
{
struct renderer_snapshot_state
{
    using view_provider = bool (*)(void *context, renderer_view &view);

    renderer_view view{1, 1};
    renderer_view_source source;
    view_provider provider{};
    void *provider_context{};
};
} // namespace corehost::window
