#pragma once

#include "source_mailbox.hpp"
#include "window_tsf_input.hpp"
#include "utility/abi_string.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/com_apartment.hpp"
#include "win32/srwlock.hpp"
#include "win32/thread.hpp"

#include <Windows.h>
#include <UIAutomationCore.h>
#include <UIAutomationCoreApi.h>

#include <cstdint>
#include <optional>
#include <mutex>
#include <string>
#include <algorithm>
#include <array>
#include <utility>
#include "utility/raw_buffer.hpp"

namespace corehost::window
{

struct window_input_event
{
    enum class kind : std::uint8_t
    {
        text,
        key,
        composition,
        commit,
        mouse,
        resize,
        focus,
        timer,
        close,
    };

    enum class mouse_button : std::uint8_t
    {
        left,
        right,
        middle,
    };

    utility::raw_u16buffer text;
    std::int16_t width{};
    std::int16_t height{};
    std::int16_t mouse_x{};
    std::int16_t mouse_y{};
    std::int16_t wheel_delta{};
    bool focused{};
    bool button_down{};
    bool moved{};
    bool control{};
    bool shift{};
    bool alt{};
    char16_t character{};
    kind type{};
    mouse_button button{};
};

static_assert(sizeof(window_input_event) == 48);

// Real-window input source. It owns only the HWND message loop and emits input
// events; TSF/UIA/clipboard and rendering stay in their own future modules.
class real_window_source final
{
  public:
    real_window_source(short width, short height, bool enable_tsf = false) noexcept : width_{width}, height_{height}, enable_tsf_{enable_tsf}
    {
    }

    real_window_source(const real_window_source &) = delete;
    real_window_source &operator=(const real_window_source &) = delete;

    ~real_window_source()
    {
        stop_and_join();
    }

    void start()
    {
        thread_ = win32::basic_thread{&real_window_source::thread_entry, this, {.name = L"corehost-real-window"}};
        ready_.wait();
        if (hwnd_ == nullptr)
        {
            win32::throw_last_error();
        }
    }

    void stop_and_join()
    {
        if (!thread_.valid())
        {
            return;
        }
        if (hwnd_ != nullptr && ::IsWindow(hwnd_) != FALSE)
        {
            (void)::PostMessageW(hwnd_, WM_CLOSE, 0, 0);
        }
        thread_.join();
    }

    [[nodiscard]] HWND handle() const noexcept
    {
        return hwnd_;
    }

    [[nodiscard]] bool try_pop(window_input_event &event)
    {
        return mailbox_.try_pop(event);
    }

    using uia_factory = IRawElementProviderSimple *(*)(void *context);

    void set_uia_factory(uia_factory factory, void *context) noexcept
    {
        uia_factory_ = factory;
        uia_factory_context_ = context;
    }

    void show() noexcept
    {
        if (hwnd_ != nullptr)
        {
            (void)::ShowWindow(hwnd_, SW_SHOWNORMAL);
            (void)::SetForegroundWindow(hwnd_);
            (void)::SetFocus(hwnd_);
        }
    }

    void set_minimum_track_size(int width, int height) noexcept
    {
        minimum_track_width_ = std::max(width, 0);
        minimum_track_height_ = std::max(height, 0);
    }

    void set_uia_root(IRawElementProviderSimple *root) noexcept
    {
        uia_root_ = root;
    }

    void stop_tsf() noexcept
    {
        std::unique_lock<win32::srwlock> lock{tsf_lock_};
        tsf_.stop();
    }

    void set_caret_rect(RECT caret) noexcept
    {
        std::unique_lock<win32::srwlock> lock{tsf_lock_};
        if (tsf_.active())
        {
            tsf_.set_caret_rect(caret);
        }
    }

    [[nodiscard]] win32::handle_view ready_event() const noexcept
    {
        return mailbox_.ready_event();
    }

  private:
    static DWORD WINAPI thread_entry(LPVOID self)
    {
        static_cast<real_window_source *>(self)->run();
        return 0;
    }

    void run()
    {
        constexpr std::u16string_view class_prefix = u"CorehostRealWindowSource";
        std::array<char16_t, 64> class_name{};
        std::ranges::copy(class_prefix, class_name.begin());
        const auto process_id = std::to_string(::GetCurrentProcessId());
        const auto class_name_end = std::ranges::copy(process_id, class_name.begin() + class_prefix.size()).out;
        const win32::u16cstring_view class_name_view{class_name.data(),
                                                     static_cast<std::size_t>(class_name_end - class_name.begin())};

        WNDCLASSEXW window_class{};
        window_class.cbSize = sizeof(window_class);
        window_class.lpfnWndProc = &real_window_source::window_proc;
        window_class.hInstance = ::GetModuleHandleW(nullptr);
        window_class.lpszClassName = utility::as_win32_c_str(class_name_view);
        window_class.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
        window_class.hIcon = static_cast<HICON>(::LoadImageW(window_class.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                             ::GetSystemMetrics(SM_CXICON),
                                                             ::GetSystemMetrics(SM_CYICON), LR_SHARED));
        window_class.hIconSm = static_cast<HICON>(::LoadImageW(window_class.hInstance, MAKEINTRESOURCEW(1), IMAGE_ICON,
                                                               ::GetSystemMetrics(SM_CXSMICON),
                                                               ::GetSystemMetrics(SM_CYSMICON), LR_SHARED));
        if (::RegisterClassExW(&window_class) == 0 && ::GetLastError() != ERROR_CLASS_ALREADY_EXISTS)
        {
            ready_.set();
            return;
        }

        hwnd_ = ::CreateWindowExW(WS_EX_NOREDIRECTIONBITMAP, utility::as_win32_c_str(class_name_view), L"corehost", WS_OVERLAPPEDWINDOW, CW_USEDEFAULT, CW_USEDEFAULT,
                                  width_, height_, nullptr, nullptr, window_class.hInstance, this);
        ready_.set();
        if (hwnd_ == nullptr)
        {
            return;
        }

        win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
        if (enable_tsf_)
        {
            tsf_.start(hwnd_);
        }

        MSG message{};
        for (;;)
        {
            if (input_paused_)
            {
                if (mailbox_.empty())
                {
                    input_paused_ = false;
                    continue;
                }

                HANDLE waits[1] = {mailbox_.space_event().get()};
                const auto wait = ::MsgWaitForMultipleObjectsEx(1, waits, INFINITE,
                                                                 QS_PAINT | QS_POSTMESSAGE | QS_SENDMESSAGE,
                                                                 MWMO_INPUTAVAILABLE);
                if (wait == WAIT_OBJECT_0)
                {
                    input_paused_ = false;
                    continue;
                }
                if (wait == WAIT_FAILED)
                {
                    win32::throw_last_error();
                }

                bool dispatched = false;
                constexpr UINT control_messages[] = {WM_CLOSE, WM_DESTROY, WM_SIZE, WM_SETFOCUS,
                                                     WM_KILLFOCUS, WM_PAINT, WM_QUIT};
                for (const auto control : control_messages)
                {
                    while (::PeekMessageW(&message, nullptr, control, control, PM_REMOVE))
                    {
                        if (message.message == WM_QUIT)
                        {
                            return;
                        }
                        ::TranslateMessage(&message);
                        ::DispatchMessageW(&message);
                        dispatched = true;
                    }
                }
                if (dispatched)
                {
                    drain_tsf();
                    continue;
                }
                continue;
            }

            if (::PeekMessageW(&message, nullptr, 0, 0, PM_NOREMOVE) == FALSE)
            {
                ::WaitMessage();
                continue;
            }

            if (is_input_message(message.message) && !mailbox_.empty())
            {
                input_paused_ = true;
                continue;
            }

            if (::PeekMessageW(&message, nullptr, 0, 0, PM_REMOVE) == FALSE)
            {
                continue;
            }
            if (message.message == WM_QUIT)
            {
                return;
            }
            ::TranslateMessage(&message);
            ::DispatchMessageW(&message);
            drain_tsf();
        }

        stop_tsf();
    }

    void drain_tsf()
    {
        if (!tsf_.active())
        {
            return;
        }

        window_tsf_input::event tsf_event;
        while (tsf_.try_pop(tsf_event))
        {
            window_input_event event;
            event.type = tsf_event.type == window_tsf_input::event::kind::commit
                             ? window_input_event::kind::commit
                             : window_input_event::kind::composition;
            event.text.assign(tsf_event.text.begin(), tsf_event.text.end());
            (void)mailbox_.try_push(std::move(event));
        }
    }

    [[nodiscard]] static bool is_input_message(UINT message) noexcept
    {
        switch (message)
        {
        case WM_CHAR:
        case WM_KEYDOWN:
        case WM_KEYUP:
        case WM_SYSKEYDOWN:
        case WM_SYSKEYUP:
        case WM_SYSCHAR:
            return true;
        default:
            return false;
        }
    }

    static bool is_text_key(UINT key) noexcept
    {
        return (key >= 'A' && key <= 'Z') || (key >= '0' && key <= '9') || key == VK_SPACE ||
               key == VK_BACK || key == VK_TAB || key == VK_RETURN ||
               (key >= VK_NUMPAD0 && key <= VK_DIVIDE) || (key >= VK_OEM_1 && key <= VK_OEM_3) ||
               (key >= VK_OEM_4 && key <= VK_OEM_8) || key == VK_OEM_102;
    }

    static LRESULT CALLBACK window_proc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam)
    {
        if (message == WM_CREATE)
        {
            const auto *create = reinterpret_cast<CREATESTRUCTW *>(lparam);
            ::SetWindowLongPtrW(hwnd, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(create->lpCreateParams));
            return 0;
        }

        auto *self = reinterpret_cast<real_window_source *>(::GetWindowLongPtrW(hwnd, GWLP_USERDATA));
        if (self == nullptr)
        {
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }

        switch (message)
        {
        case WM_LBUTTONDOWN:
        case WM_LBUTTONUP:
        case WM_MOUSEMOVE: {
            if (message == WM_LBUTTONDOWN)
            {
                (void)::SetCapture(hwnd);
            }
            else if (message == WM_LBUTTONUP)
            {
                (void)::ReleaseCapture();
            }
            else if (message == WM_MOUSEMOVE)
            {
                TRACKMOUSEEVENT tracking{sizeof(TRACKMOUSEEVENT), TME_LEAVE, hwnd, 0};
                (void)::TrackMouseEvent(&tracking);
            }
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.mouse_x = static_cast<std::int16_t>(LOWORD(lparam));
            event.mouse_y = static_cast<std::int16_t>(HIWORD(lparam));
            event.button = window_input_event::mouse_button::left;
            event.moved = message == WM_MOUSEMOVE;
            event.button_down = message != WM_LBUTTONUP && (wparam & MK_LBUTTON) != 0;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_TIMER: {
            window_input_event event;
            event.type = window_input_event::kind::timer;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_MOUSELEAVE: {
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = window_input_event::mouse_button::left;
            event.mouse_x = -1;
            event.mouse_y = -1;
            event.moved = true;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_MOUSEWHEEL: {
            POINT point{static_cast<short>(LOWORD(lparam)), static_cast<short>(HIWORD(lparam))};
            (void)::ScreenToClient(hwnd, &point);
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = window_input_event::mouse_button::middle;
            event.mouse_x = static_cast<std::int16_t>(point.x);
            event.mouse_y = static_cast<std::int16_t>(point.y);
            event.wheel_delta = static_cast<std::int16_t>(GET_WHEEL_DELTA_WPARAM(wparam));
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_RBUTTONDOWN:
        case WM_RBUTTONUP:
        case WM_MBUTTONDOWN:
        case WM_MBUTTONUP: {
            window_input_event event;
            event.type = window_input_event::kind::mouse;
            event.button = (message == WM_RBUTTONDOWN || message == WM_RBUTTONUP)
                               ? window_input_event::mouse_button::right
                               : window_input_event::mouse_button::middle;
            event.mouse_x = static_cast<std::int16_t>(LOWORD(lparam));
            event.mouse_y = static_cast<std::int16_t>(HIWORD(lparam));
            event.button_down = message == WM_RBUTTONDOWN || message == WM_MBUTTONDOWN;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_CHAR: {
            if (wparam >= 1 && wparam <= 26 && wparam != 8 && wparam != 9 && wparam != 10 && wparam != 13)
            {
                return 0;
            }
            window_input_event event;
            event.type = window_input_event::kind::text;
            event.character = static_cast<char16_t>(wparam);
            event.control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_KEYDOWN:
        case WM_SYSKEYDOWN: {
            const bool control = (::GetKeyState(VK_CONTROL) & 0x8000) != 0;
            const bool alt = (::GetKeyState(VK_MENU) & 0x8000) != 0;
            if (!control && !alt && is_text_key(static_cast<UINT>(wparam)))
            {
                return 0;
            }
            window_input_event event;
            event.type = window_input_event::kind::key;
            event.character = static_cast<char16_t>(wparam);
            event.control = control;
            event.shift = (::GetKeyState(VK_SHIFT) & 0x8000) != 0;
            event.alt = alt;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_SIZE: {
            window_input_event event;
            event.type = window_input_event::kind::resize;
            event.width = static_cast<std::int16_t>(LOWORD(lparam));
            event.height = static_cast<std::int16_t>(HIWORD(lparam));
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_SETFOCUS:
        case WM_KILLFOCUS: {
            window_input_event event;
            event.type = window_input_event::kind::focus;
            event.focused = message == WM_SETFOCUS;
            (void)self->mailbox_.try_push(std::move(event));
            return 0;
        }
        case WM_GETMINMAXINFO: {
            auto *info = reinterpret_cast<MINMAXINFO *>(lparam);
            if (self->minimum_track_width_ > 0)
            {
                info->ptMinTrackSize.x = std::max<LONG>(info->ptMinTrackSize.x, self->minimum_track_width_);
            }
            if (self->minimum_track_height_ > 0)
            {
                info->ptMinTrackSize.y = std::max<LONG>(info->ptMinTrackSize.y, self->minimum_track_height_);
            }
            return 0;
        }
        case WM_CLOSE: {
            window_input_event event;
            event.type = window_input_event::kind::close;
            (void)self->mailbox_.try_push(std::move(event));
            ::DestroyWindow(hwnd);
            return 0;
        }
        case WM_GETOBJECT:
            if (self->uia_root_ == nullptr && self->uia_factory_ != nullptr)
            {
                self->uia_root_ = self->uia_factory_(self->uia_factory_context_);
            }
            if (self->uia_root_ != nullptr && static_cast<LONG>(lparam) == UiaRootObjectId)
            {
                return ::UiaReturnRawElementProvider(hwnd, wparam, lparam, self->uia_root_);
            }
            break;
        case WM_DESTROY:
            ::PostQuitMessage(0);
            return 0;
        default:
            return ::DefWindowProcW(hwnd, message, wparam, lparam);
        }
    }



    IRawElementProviderSimple *uia_root_{};
    uia_factory uia_factory_{};
    void *uia_factory_context_{};
    short width_{};
    short height_{};
    int minimum_track_width_{};
    int minimum_track_height_{};
    bool enable_tsf_{};
    HWND hwnd_{};
    window_tsf_input tsf_;
    win32::srwlock tsf_lock_;
    win32::event ready_{win32::create_tag, true, false};
    coreio::source_mailbox<window_input_event> mailbox_;
    win32::basic_thread thread_;
    bool input_paused_{};
};

} // namespace corehost::window