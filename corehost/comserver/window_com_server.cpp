#include "window_com_server.hpp"

#include "com_server.hpp"

#include "com/clsid.hpp"
#include "com/com_base.hpp"
#include "com/com_ptr.hpp"
#include "com/register.hpp"
#include "IConsoleHandoff.h"
#include "ITerminalHandoff.h"
#include "os/Console/conmsgl1.h"
#include "utility/log.hpp"
#include "win32/com_apartment.hpp"
#include "win32/error.hpp"
#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/hresult.hpp"

#include <Windows.h>
#include <objbase.h>
#include <algorithm>
#include <cstring>
#include <memory>
#include <mutex>

namespace condrv_io = corehost::coreio;

namespace corehost::comserver
{

namespace
{

coreio::io_msg make_connect_msg(PCCONSOLE_PORTABLE_ATTACH_MSG msg) noexcept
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

void read_input(win32::handle_view server, const coreio::io_msg &msg, ULONG offset, void *buffer, ULONG size)
{
    CD_IO_OPERATION op{};
    op.Identifier = msg.descriptor.Identifier;
    op.Buffer.Offset = offset;
    op.Buffer.Data = buffer;
    op.Buffer.Size = size;
    DWORD returned = 0;
    if (!::DeviceIoControl(server.get(), condrv_io::IOCTL_READ_INPUT, &op, sizeof(op), nullptr, 0, &returned, nullptr))
        win32::throw_last_error();
}

CONSOLE_SERVER_MSG read_connect_message(win32::handle_view server, PCCONSOLE_PORTABLE_ATTACH_MSG attach_msg)
{
    const auto connect_io = make_connect_msg(attach_msg);
    CONSOLE_SERVER_MSG info{};
    read_input(server, connect_io, 0, &info, sizeof(info));
    return info;
}

struct window_console_handoff final : com::implements<window_console_handoff, IConsoleHandoff, IClassFactory>
{
    win32::event &notifier;
    window_handoff_result &result;

    window_console_handoff(win32::event &n, window_handoff_result &r) noexcept : notifier(n), result(r) {}

    HRESULT STDMETHODCALLTYPE CreateInstance(IUnknown *outer, REFIID riid, void **obj) noexcept override
    {
        if (outer)
            return CLASS_E_NOAGGREGATION;
        return QueryInterface(riid, obj);
    }

    HRESULT STDMETHODCALLTYPE LockServer(BOOL) noexcept override
    {
        return S_OK;
    }

    HRESULT STDMETHODCALLTYPE EstablishHandoff(HANDLE server, HANDLE input_event, PCCONSOLE_PORTABLE_ATTACH_MSG msg,
                                               HANDLE signal_pipe, HANDLE inbox_process, HANDLE *process) override
    try
    {
        std::unique_lock lock{notifier, std::adopt_lock};
        LOG("window COM handoff received server=%p event=%p msg=%p signal=%p inbox=%p", server, input_event, msg,
            signal_pipe, inbox_process);

        if (!process)
            return E_INVALIDARG;
        *process = nullptr;

        auto dup_server = win32::duplicate_handle(win32::handle_view(server));
        const auto connect_info = read_connect_message(dup_server.view(), msg);

        result.connect = make_connect_msg(msg);
        const auto copy_size = std::min<std::size_t>(sizeof(result.connect.body), sizeof(connect_info));
        std::memcpy(result.connect.body, &connect_info, copy_size);
        result.connect.descriptor.InputSize = static_cast<ULONG>(copy_size);

        result.width = connect_info.ScreenBufferSize.X > 0 ? connect_info.ScreenBufferSize.X : 120;
        result.height = connect_info.ScreenBufferSize.Y > 0 ? connect_info.ScreenBufferSize.Y : 30;
        result.server = std::move(dup_server);

        auto proc = win32::duplicate_self();
        *process = proc.release();
        LOG("window COM handoff prepared server=%p size=%dx%d", result.server.get(), result.width, result.height);
        return S_OK;
    }
    catch (...)
    {
        LOG("serious: window COM handoff failed");
        return E_FAIL;
    }
};

} // namespace

window_handoff_result window_com_server_entry()
{
    LOG("window COM server entry started");
    window_handoff_result result{};
    win32::com_apartment apartment{COINIT_MULTITHREADED};
    win32::event notifier{win32::create_tag, true, false};
    auto handoff = com::make<window_console_handoff>(notifier, result);
    auto factory = handoff.as<IClassFactory>();
    auto registration = com::register_object(clsid::corehost_console, factory);
    notifier.wait();
    LOG("window COM server entry returning server=%p", result.server.get());
    return result;
}

} // namespace corehost::comserver