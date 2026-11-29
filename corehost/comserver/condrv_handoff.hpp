#pragma once

#include "condrv_io.hpp"
#include "IConsoleHandoff.h"
#include "ITerminalHandoff.h"
#include "os/Console/conmsgl1.h"
#include "win32/error.hpp"
#include "win32/handle.hpp"

namespace corehost::comserver
{

// Builds the descriptor-only io_msg carried by CONSOLE_PORTABLE_ATTACH_MSG.
// The body is intentionally empty; callers that need the CONNECT payload use
// read_connect_message below.
[[nodiscard]] inline coreio::io_msg make_connect_msg(PCCONSOLE_PORTABLE_ATTACH_MSG msg) noexcept
{
    coreio::io_msg m{};
    m.descriptor.Identifier.LowPart = msg->IdLowPart;
    m.descriptor.Identifier.HighPart = msg->IdHighPart;
    m.descriptor.Process = static_cast<decltype(m.descriptor.Process)>(msg->Process);
    m.descriptor.Object = static_cast<decltype(m.descriptor.Object)>(msg->Object);
    m.descriptor.Function = msg->Function;
    m.descriptor.InputSize = msg->InputSize;
    m.descriptor.OutputSize = msg->OutputSize;
    return m;
}

inline void read_input(win32::handle_view server, const coreio::io_msg &msg, ULONG offset, void *buffer, ULONG size)
{
    CD_IO_OPERATION op{};
    op.Identifier = msg.descriptor.Identifier;
    op.Buffer.Offset = offset;
    op.Buffer.Data = buffer;
    op.Buffer.Size = size;

    DWORD returned = 0;
    if (!::DeviceIoControl(server.get(), coreio::IOCTL_READ_INPUT, &op, sizeof(op), nullptr, 0, &returned, nullptr))
        win32::throw_last_error();
}

[[nodiscard]] inline CONSOLE_SERVER_MSG read_connect_message(win32::handle_view server,
                                                             PCCONSOLE_PORTABLE_ATTACH_MSG attach_msg)
{
    const auto connect_io = make_connect_msg(attach_msg);
    CONSOLE_SERVER_MSG info{};
    read_input(server, connect_io, 0, &info, sizeof(info));
    return info;
}

} // namespace corehost::comserver