#pragma once

#include "conpty_app.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32_transport.hpp"

#include <cstddef>

namespace corehost::corepty
{

struct conpty_session_config
{
    short width{};
    short height{};
    bool inherit_cursor{};
    config::text_measurement text_measurement{config::default_text_measurement};
    bool ambiguous_is_wide{};
    unsigned long attached_process_id{};
};

// ConPTY entry composition. The old session/server assembly is gone; the
// production path is conpty_app.
inline void run_conpty_session(win32::handle_view server, win32::handle_view event, win32::handle_view condrv_input,
                               win32::handle_view condrv_output, win32::handle_view vt_in, win32::handle_view vt_out,
                               win32::handle_view signal_pipe, const conpty_session_config &config)
{
    (void)condrv_input;
    (void)condrv_output;

    const auto width = config.width > 0 ? static_cast<std::size_t>(config.width) : std::size_t{120};
    const auto height = config.height > 0 ? static_cast<std::size_t>(config.height) : std::size_t{30};

    win32::event transport_stop{win32::create_tag, true, false};
    coreio::win32_transport transport{server, event, transport_stop.view()};
    conpty::conpty_app app{transport,
                           vt_in,
                           vt_out,
                           signal_pipe,
                           server,
                           static_cast<short>(width),
                           static_cast<short>(height),
                           config.text_measurement,
                           config.ambiguous_is_wide,
                           config.attached_process_id,
                           config.inherit_cursor,
                           transport_stop.view()};
    app.run();
}

} // namespace corehost::corepty
