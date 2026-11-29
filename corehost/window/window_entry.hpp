#pragma once

#include <string>
#include <string_view>
#include "config.hpp"

namespace corehost::window
{

// Window-mode entry point. It creates the ConDrv server, then the in-process
// console session, and finally starts the top-level window.
void window_entry(std::u16string_view title, std::u16string client_command_line,
                  const corehost_config &config);

} // namespace corehost::window
