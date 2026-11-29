#pragma once

#include <string>
#include "config.hpp"
#include "win32/string.hpp"

namespace corehost::window
{

// Applies module-name/environment overrides to the persisted window config.
[[nodiscard]] corehost_config resolve_window_config(const corehost_config &config);

// Window-mode entry point. It creates the ConDrv server, then the in-process
// console session, and finally starts the top-level window.
void window_entry(win32::wcstring_view title, std::wstring client_command_line,
                  const corehost_config &config);

} // namespace corehost::window
