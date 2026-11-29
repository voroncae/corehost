#pragma once

#include "condrv_io.hpp"
#include "condrv_server_source.hpp"
#include "console_ctrl.hpp"
#include "process_registry.hpp"
#include "console_connection_ingress.hpp"
#include "console_kernel.hpp"
#include "console_kernel_ingress.hpp"
#include "console_raw_ingress.hpp"
#include "console_server_frame_pump.hpp"
#include "console_server_ingress.hpp"
#include "real_window_source.hpp"
#include "renderer_view_worker.hpp"
#include "scrollbar.hpp"
#include "window_clipboard.hpp"
#include "uia_provider.hpp"

#include "win32/event.hpp"
#include "win32/handle.hpp"
#include "win32/com_apartment.hpp"

#include <Windows.h>
#include <cmath>
#include <dwmapi.h>

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>

namespace corehost::window
{

// Real-window composition: real HWND input, ConDrv server, console kernel and
// renderer_view worker. Clipboard/UIA/TSF composition are separate modules.
template <typename Transport>
class real_window_app final
{
  public:
    real_window_app(Transport &transport, win32::handle_view server, coreio::io_msg *initial_connect, short width,
                    short height, const corehost_config &config, win32::handle_view transport_stop = {})
        : transport_{transport}, kernel_{static_cast<std::size_t>(width), static_cast<std::size_t>(height)},
          kernel_ingress_{kernel_, config.console.text_measurement, config.console.ambiguous_is_wide},
          connection_{server, win32::handle_view{}, win32::handle_view{}, kernel_},
          raw_{kernel_}, server_ingress_{connection_, kernel_ingress_, raw_, server},
          server_{transport_}, pump_{server_ingress_}, server_handle_{server}, transport_stop_{transport_stop},
          window_{static_cast<short>(width * 8), static_cast<short>(height * 16)}, config_{config},
          clipboard_{config.clipboard}, renderer_{config_, u"corehost"}
    {
        kernel_.state().output_mode = 0x0001 | 0x0002 | 0x0004;
        LOG2("app console text_measurement=%d ambiguous_is_wide=%d",
             static_cast<int>(config.console.text_measurement), config.console.ambiguous_is_wide ? 1 : 0);
        kernel_.input().set_space_event(&input_space_);
        coreio::set_server_info(server, input_event_.view());
        if (initial_connect != nullptr && connection_.handle(*initial_connect))
        {
            coreio::complete_io(server_handle_, initial_connect->complete);
        }
    }

    real_window_app(const real_window_app &) = delete;
    real_window_app &operator=(const real_window_app &) = delete;

    ~real_window_app()
    {
        LOG2("app wait stop");
        stop_components();
        LOG2("app stopped");
    }

    [[nodiscard]] HWND window_handle() const noexcept
    {
        return window_.handle();
    }

    void select_cells(std::size_t anchor_x, std::size_t anchor_y, std::size_t caret_x, std::size_t caret_y)
    {
        kernel_.state().set_selection(anchor_x, anchor_y, caret_x, caret_y);
    }

    [[nodiscard]] std::u16string uia_document_text()
    {
        std::unique_lock<win32::srwlock> lock{uia_mutex_};
        std::u16string result;
        for (std::size_t y = 0; y < uia_view_.buffer().height(); ++y)
        {
            for (std::size_t x = 0; x < uia_view_.buffer().width(); ++x)
            {
                const auto &cell = uia_view_.buffer().at(x, y);
                if (!uia_view_.buffer().is_trailing(x, y))
                {
                    result.push_back(cell.primary());
                }
            }
            result.push_back(u'\n');
        }
        return result;
    }

    [[nodiscard]] bool copy_selection_to_clipboard()
    {
        return copy_selection();
    }

    void request_stop() noexcept
    {
        (void)::SetEvent(quit_.get());
        if (transport_stop_.valid())
        {
            (void)::SetEvent(transport_stop_.get());
        }
    }

    void update_minimum_window_size()
    {
        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE)
        {
            return;
        }
        const auto grid = renderer_.grid_size();
        const auto columns = grid.columns;
        const auto rows = grid.rows;
        const auto client_width = client.right - client.left;
        const auto client_height = client.bottom - client.top;
        if (columns < 2 || rows < 2 || client_width <= 0 || client_height <= 0)
        {
            return;
        }
        const auto cell_width = static_cast<double>(client_width) / static_cast<double>(columns);
        const auto cell_height = static_cast<double>(client_height) / static_cast<double>(rows);
        const auto minimum_client_width =
            static_cast<int>(std::ceil(static_cast<double>(default_min_columns) * cell_width));
        const auto minimum_client_height =
            static_cast<int>(std::ceil(static_cast<double>(default_min_rows) * cell_height));
        RECT frame{0, 0, minimum_client_width, minimum_client_height};
        const auto style = ::GetWindowLongPtrW(window_.handle(), GWL_STYLE);
        const auto ex_style = ::GetWindowLongPtrW(window_.handle(), GWL_EXSTYLE);
        (void)::AdjustWindowRectExForDpi(&frame, static_cast<DWORD>(style), FALSE, static_cast<DWORD>(ex_style),
                                         ::GetDpiForWindow(window_.handle()));
        window_.set_minimum_track_size(frame.right - frame.left, frame.bottom - frame.top);
    }

    void start()
    {

        LOG2("app start window");
        window_.start();
        LOG2("app window created");
        if (config_.accessibility.uia_enable)
        {
            window_.set_uia_factory(&real_window_app::uia_factory_callback, this);
        }

        renderer_.set_transparent_background(apply_window_appearance());
        window_.show();
        kernel_.api().set_window_handle(reinterpret_cast<std::uintptr_t>(window_.handle()));
        submit_view();
        renderer_.start(window_.handle());
        (void)::WaitForSingleObject(renderer_.grid_event().get(), 1000);
        const auto initial_grid = renderer_.grid_size();
        if (initial_grid.columns > 1 && initial_grid.rows > 1)
        {
            kernel_ingress_.apply_resize(static_cast<std::uint16_t>(initial_grid.columns),
                                         static_cast<std::uint16_t>(initial_grid.rows));
            update_minimum_window_size();
        }
        LOG2("app server start");
        server_.start();
    }

    void wait()
    {        const HANDLE waits[] = {
            quit_.get(),
            server_.ready_event().get(),
            server_.stopped_event().get(),
            window_.ready_event().get(),
            renderer_.grid_event().get(),
        };

        for (;;)
        {
            if (kernel_.input().full())
            {
                ::ResetEvent(input_space_.get());
                const HANDLE full_waits[] = {
                    quit_.get(),
                    server_.stopped_event().get(),
                    input_space_.get(),
                };
                const auto full_wait = ::WaitForMultipleObjects(3, full_waits, FALSE, INFINITE);
                if (full_wait == WAIT_OBJECT_0 || full_wait == WAIT_OBJECT_0 + 1)
                {
                    break;
                }
                if (full_wait != WAIT_OBJECT_0 + 2)
                {
                    win32::throw_last_error();
                }
                continue;
            }

            const auto wait = ::WaitForMultipleObjects(5, waits, FALSE, INFINITE);
            if (wait == WAIT_OBJECT_0 || wait == WAIT_OBJECT_0 + 2)
            {
                break;
            }
            if (wait == WAIT_OBJECT_0 + 1)
            {
                
                typename decltype(server_)::frame frame;
                while (server_.try_pop(frame))
                {
                    
                    pump_.handle(frame);
                    
                }
                (void)kernel_.take_output();
                if (!kernel_.input().empty())
                {
                    input_event_.set();
                    (void)pump_.complete_pending();
                }
                if (kernel_.input().empty())
                {
                    input_event_.reset();
                }
                submit_view();
                continue;
            }
            if (wait == WAIT_OBJECT_0 + 3)
            {
                LOG2("app window ready");
                window_input_event event;
                bool closed = false;
                while (window_.try_pop(event))
                {
                    closed = handle_input(event) || closed;
                }
                if (closed)
                {
                    break;
                }
                (void)pump_.complete_pending();
                if (kernel_.input().empty())
                {
                    input_event_.reset();
                }
                submit_view();
                continue;
            }
            if (wait == WAIT_OBJECT_0 + 4)
            {
                const auto grid = renderer_.grid_size();
                LOG2("app grid event columns=%zu rows=%zu screen=%zux%zu", grid.columns, grid.rows,
                     kernel_.screen().width(), kernel_.screen().height());
                const auto columns = grid.columns;
                const auto rows = grid.rows;
                if (columns > 1 && rows > 1 &&
                    (kernel_.screen().width() != columns || kernel_.screen().height() != rows))
                {
                    kernel_ingress_.apply_resize(static_cast<std::uint16_t>(columns),
                                                 static_cast<std::uint16_t>(rows));
                    kernel_.input().push(consoleinput::input_event{
                        .type = consoleinput::input_event_type::window,
                        .window = consoleinput::window_event{
                            .width = static_cast<std::int16_t>(columns),
                            .height = static_cast<std::int16_t>(rows),
                        },
                    });
                    input_event_.set();
                    (void)pump_.complete_pending();
                    submit_view();
                }
                continue;
            }
            win32::throw_last_error();
        }

        LOG2("app wait stop");
        stop_components();
        LOG2("app stopped");
    }

    void run()
    {
        win32::com_apartment apartment{COINIT_APARTMENTTHREADED};
        start();
        wait();
    }

  private:
    static IRawElementProviderSimple *uia_factory_callback(void *context)
    {
        return static_cast<real_window_app *>(context)->install_uia_provider();
    }

    IRawElementProviderSimple *install_uia_provider()
    {
        auto provider = winrt::make<uia_provider>(window_.handle(), uia_view_, uia_mutex_);
        uia_provider_ = provider.as<IRawElementProviderSimple>();
        uia_events_ = provider.as<IUiaEvents>();
        return uia_provider_.get();
    }

    bool apply_window_appearance() noexcept
    {
        const auto hwnd = window_.handle();
        BOOL dark = theme_is_dark(config_.color.mode, true) ? TRUE : FALSE;
        (void)::DwmSetWindowAttribute(hwnd, 20, &dark, sizeof(dark));
        bool backdrop_applied = false;
        if (config_.window_behavior.backdrop != backdrop_mode::none)
        {
            const int backdrop = config_.window_behavior.backdrop == backdrop_mode::mica ? 2 : 3;
            const auto result = ::DwmSetWindowAttribute(hwnd, 38, &backdrop, sizeof(backdrop));
            backdrop_applied = SUCCEEDED(result);
            LOG2("window backdrop mode=%d hr=%08x", backdrop, static_cast<unsigned>(result));
        }
        if (!config_.window_behavior.shadow)
        {
            const int policy = 1; // DWMNCRP_DISABLED
            (void)::DwmSetWindowAttribute(hwnd, 2, &policy, sizeof(policy)); // DWMWA_NCRENDERING_POLICY
        }
        if (config_.window_behavior.opacity < 255)
        {
            const auto style = ::GetWindowLongPtrW(hwnd, GWL_EXSTYLE);
            (void)::SetWindowLongPtrW(hwnd, GWL_EXSTYLE, style | WS_EX_LAYERED);
            (void)::SetLayeredWindowAttributes(hwnd, 0, config_.window_behavior.opacity, LWA_ALPHA);
        }
        return backdrop_applied;
    }

    bool handle_input(const window_input_event &event)
    {
        LOG2("app input type=%u char=%04x", static_cast<unsigned>(event.type),
             static_cast<unsigned>(event.character));
        consoleinput::key_event key{};
        switch (event.type)
        {
        case window_input_event::kind::text: {
            scrollbar_focused_ = false;
            stop_scroll_repeat();
            if (kernel_.screen().alternate_active() && (event.control || event.alt) &&
                (event.character == u'\b' || event.character == u'\x7f'))
            {
                return false;
            }
            if (vt_input_active() && event.character == u'\b')
            {
                if (event.control)
                {
                    return false;
                }
                push_vt_text(u"\x7f");
                return false;
            }
            if (vt_input_active() && event.character == u'\x7f')
            {
                if (!event.control)
                {
                    push_vt_text(u"\x7f");
                }
                return false;
            }
            if (event.character == u'\x1b')
            {
                return false;
            }
            if (vt_input_active() && event.character == u'\t' && event.shift)
            {
                push_vt_text(u"\x1b[Z");
                return false;
            }
            auto key = consoleinput::key_from_character(event.character);
            key.control_state = static_cast<std::uint32_t>((event.control ? 0x0008U : 0U) |
                                                            (event.shift ? 0x0010U : 0U) |
                                                            (event.alt ? 0x0002U : 0U));
            kernel_.input().push(consoleinput::input_event{
                .type = consoleinput::input_event_type::key,
                .key = key,
            });
            input_event_.set();
            return false;
        }
        case window_input_event::kind::key:
            if (handle_scrollbar_key(event))
            {
                return false;
            }
            if (vt_input_active())
            {
                if (event.character == VK_BACK && event.control)
                {
                    push_vt_text(u"\x08");
                    return false;
                }
                if (event.character == VK_ESCAPE)
                {
                    kernel_.input().push(consoleinput::input_event{
                        .type = consoleinput::input_event_type::key,
                        .key =
                            consoleinput::key_event{
                                .character = u'\x1b',
                                .key = static_cast<consoleinput::virtual_key>(VK_ESCAPE),
                                .key_down = true,
                            },
                    });
                    kernel_.input().push(consoleinput::input_event{
                        .type = consoleinput::input_event_type::key,
                        .key =
                            consoleinput::key_event{
                                .key = static_cast<consoleinput::virtual_key>(VK_ESCAPE),
                                .key_down = false,
                            },
                    });
                    input_event_.set();
                    return false;
                }
                const auto sequence = vt_key_sequence(static_cast<std::uint16_t>(event.character), event.control,
                                                     event.shift, event.alt);
                if (!sequence.empty())
                {
                    push_vt_text(sequence);
                    return false;
                }
                if (event.control && !event.alt && event.character >= u'A' && event.character <= u'Z')
                {
                    const char16_t control_character = static_cast<char16_t>(event.character - u'A' + 1);
                    push_vt_text(std::u16string_view{&control_character, 1});
                    return false;
                }
            }
            if (!event.control && !event.alt)
            {
                scrollbar_focused_ = false;
            }
            if (!kernel_.screen().alternate_active() && event.control &&
                (event.character == u'C' || event.character == u'c'))
            {
                const auto &selection = kernel_.state().selection();
                if (selection.active &&
                    (selection.anchor_x != selection.caret_x || selection.anchor_y != selection.caret_y))
                {
                    copy_selection();
                }
                else
                {
                    deliver_ctrl_event(CTRL_C_EVENT);
                }
                return false;
            }
            if (!kernel_.screen().alternate_active() && event.control &&
                (event.character == u'V' || event.character == u'v'))
            {
                paste_clipboard();
                return false;
            }
            key = consoleinput::key_event{
                .key = static_cast<consoleinput::virtual_key>(event.character),
                .control_state = static_cast<std::uint32_t>((event.control ? 0x0008U : 0U) |
                                                             (event.shift ? 0x0010U : 0U) |
                                                             (event.alt ? 0x0002U : 0U)),
            };
            if (event.control && event.character >= u'A' && event.character <= u'Z')
            {
                key.character = static_cast<char16_t>(event.character - u'A' + 1);
            }
            kernel_.input().push(consoleinput::input_event{
                .type = consoleinput::input_event_type::key,
                .key = key,
            });
            input_event_.set();
            return false;
        case window_input_event::kind::mouse:
            update_scrollbar_hover(event);
            if (handle_scrollbar_mouse(event))
            {
                return false;
            }
            if (event.button == window_input_event::mouse_button::left)
            {
                if (!vt_mouse_active() && (kernel_.state().input_mode & 0x0010) == 0)
                {
                    update_selection(event);
                }
            }
            forward_mouse(event);
            return false;
        case window_input_event::kind::commit:
            composition_.clear();
            kernel_ingress_.feed_input(std::u16string_view{event.text.data(), event.text.size()});
            return false;
        case window_input_event::kind::resize:
            renderer_.request_redraw();
            return false;
        case window_input_event::kind::timer:
            (void)handle_scroll_timer();
            return false;
        case window_input_event::kind::close:
            return true;
        case window_input_event::kind::composition:
            composition_.assign(event.text.begin(), event.text.end());
            return false;
        case window_input_event::kind::focus:
            focused_ = event.focused;
            if (!focused_)
            {
                composition_.clear();
                scrollbar_focused_ = false;
                dragging_scrollbar_ = false;
                stop_scroll_repeat();
            }
            submit_view();
            return false;
        }
        return false;
    }

    [[nodiscard]] bool vt_input_active() const noexcept
    {
        return (kernel_.state().input_mode & 0x0200) != 0;
    }

    void push_vt_text(std::u16string_view text)
    {
        if (text.empty())
        {
            return;
        }
        consoleinput::input_event event;
        event.type = consoleinput::input_event_type::text;
        event.text.assign(text.begin(), text.end());
        kernel_.input().push(std::move(event));
        input_event_.set();
    }

    [[nodiscard]] static utility::raw_u16string vt_key_sequence(std::uint16_t key, bool control, bool shift, bool alt)
    {
        const auto modifiers = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (control ? 4 : 0);
        const auto append_number = [](utility::raw_u16string &text, int value) {
            for (const auto ch : std::to_string(value))
            {
                text.push_back(static_cast<char16_t>(ch));
            }
        };
        const auto with_parameters = [&](int code, char16_t final, bool tilde) {
            utility::raw_u16string text;
            text.push_back(u'\x1b');
            text.push_back(u'[');
            append_number(text, code);
            if (modifiers != 1)
            {
                text.push_back(u';');
                append_number(text, modifiers);
            }
            text.push_back(final);
            if (tilde)
            {
                text.push_back(u'~');
            }
            return text;
        };
        const auto cursor_key = [&](char16_t final) {
            if (modifiers == 1)
            {
                return utility::raw_u16string{u'\x1b', u'[', final};
            }
            return with_parameters(1, final, false);
        };

        switch (key)
        {
        case VK_UP:
            return cursor_key(u'A');
        case VK_DOWN:
            return cursor_key(u'B');
        case VK_RIGHT:
            return cursor_key(u'C');
        case VK_LEFT:
            return cursor_key(u'D');
        case VK_HOME:
            return cursor_key(u'H');
        case VK_END:
            return cursor_key(u'F');
        case VK_INSERT:
            return with_parameters(2, u'~', false);
        case VK_DELETE:
            return with_parameters(3, u'~', false);
        case VK_PRIOR:
            return with_parameters(5, u'~', false);
        case VK_NEXT:
            return with_parameters(6, u'~', false);
        case VK_F1:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'P'} : with_parameters(1, u'P', false);
        case VK_F2:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'Q'} : with_parameters(1, u'Q', false);
        case VK_F3:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'R'} : with_parameters(1, u'R', false);
        case VK_F4:
            return modifiers == 1 ? utility::raw_u16string{u'\x1b', u'O', u'S'} : with_parameters(1, u'S', false);
        case VK_F5:
            return with_parameters(15, u'~', false);
        case VK_F6:
            return with_parameters(17, u'~', false);
        case VK_F7:
            return with_parameters(18, u'~', false);
        case VK_F8:
            return with_parameters(19, u'~', false);
        case VK_F9:
            return with_parameters(20, u'~', false);
        case VK_F10:
            return with_parameters(21, u'~', false);
        case VK_F11:
            return with_parameters(23, u'~', false);
        case VK_F12:
            return with_parameters(24, u'~', false);
        default:
            return {};
        }
    }

    [[nodiscard]] bool vt_mouse_active() const noexcept
    {
        return (kernel_.state().input_mode & 0x0200) != 0 && kernel_.state().mouse_tracking() &&
               kernel_.state().private_modes.test(1006);
    }

    void push_vt_mouse(int x, int y, std::uint32_t buttons, bool moved, bool wheel_event, int wheel_delta)
    {
        int code = 3;
        bool release = false;
        if (wheel_event)
        {
            code = wheel_delta > 0 ? 64 : 65;
        }
        else if (moved)
        {
            code = 32;
            if ((buttons & 0x0001u) != 0)
                code += 0;
            else if ((buttons & 0x0004u) != 0)
                code += 1;
            else if ((buttons & 0x0002u) != 0)
                code += 2;
            else
                code += 3;
        }
        else if ((buttons & 0x0001u) != 0)
        {
            code = 0;
        }
        else if ((buttons & 0x0004u) != 0)
        {
            code = 1;
        }
        else if ((buttons & 0x0002u) != 0)
        {
            code = 2;
        }
        else
        {
            release = true;
        }
        if ((::GetKeyState(VK_SHIFT) & 0x8000) != 0)
            code += 4;
        if ((::GetKeyState(VK_MENU) & 0x8000) != 0)
            code += 8;
        if ((::GetKeyState(VK_CONTROL) & 0x8000) != 0)
            code += 16;

        utility::raw_u16string sequence;
        sequence.push_back(u'\x1b');
        sequence.push_back(u'[');
        sequence.push_back(u'<');
        for (const auto ch : std::to_string(code))
            sequence.push_back(static_cast<char16_t>(ch));
        sequence.push_back(u';');
        for (const auto ch : std::to_string(x + 1))
            sequence.push_back(static_cast<char16_t>(ch));
        sequence.push_back(u';');
        for (const auto ch : std::to_string(y + 1))
            sequence.push_back(static_cast<char16_t>(ch));
        sequence.push_back(release ? u'm' : u'M');
        kernel_.input().push(consoleinput::input_event{
            .type = consoleinput::input_event_type::text,
            .text = std::move(sequence),
        });
        input_event_.set();
    }

    void forward_mouse(const window_input_event &event)
    {
        if (!event.moved)
        {
            LOG2("mouse button=%d down=%d x=%d y=%d mode=%x tracking=%d alt=%d",
                 static_cast<int>(event.button), event.button_down ? 1 : 0, event.mouse_x, event.mouse_y,
                 kernel_.state().input_mode, kernel_.state().mouse_tracking() ? 1 : 0,
                 kernel_.screen().alternate_active() ? 1 : 0);
        }
        if (event.wheel_delta != 0)
        {
            if (kernel_.screen().alternate_active() && vt_mouse_active())
            {
                RECT client{};
                if (::GetClientRect(window_.handle(), &client) == TRUE && client.right > 0 && client.bottom > 0)
                {
                    const auto columns = kernel_.screen().width();
                    const auto rows = kernel_.screen().height();
                    const auto cell_x = std::min(columns - 1, static_cast<std::size_t>(event.mouse_x) * columns /
                                                                    static_cast<std::size_t>(client.right));
                    const auto cell_y = std::min(rows - 1, static_cast<std::size_t>(event.mouse_y) * rows /
                                                                static_cast<std::size_t>(client.bottom));
                    push_vt_mouse(static_cast<int>(cell_x), static_cast<int>(cell_y), 0, false, true,
                                  event.wheel_delta);
                    return;
                }
            }
            LOG2("wheel delta=%d alternate=%d", event.wheel_delta, kernel_.screen().alternate_active() ? 1 : 0);
            if (!kernel_.screen().alternate_active())
            {
                renderer_.scroll_by_wheel(event.wheel_delta);
                return;
            }
            kernel_.input().push(consoleinput::input_event{
                .type = consoleinput::input_event_type::mouse,
                .mouse = consoleinput::mouse_event{
                    .x = 0,
                    .y = 0,
                    .button_state = static_cast<std::uint32_t>(static_cast<std::uint16_t>(event.wheel_delta)) << 16,
                    .event_flags = 0x0004U,
                },
            });
            input_event_.set();
            return;
        }
        if ((kernel_.state().input_mode & 0x0010) == 0 &&
            !kernel_.state().mouse_tracking())
        {
            return;
        }

        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE)
        {
            return;
        }
        const auto client_width = static_cast<std::size_t>(client.right - client.left);
        const auto client_height = static_cast<std::size_t>(client.bottom - client.top);
        if (client_width == 0 || client_height == 0)
        {
            return;
        }

        const auto columns = kernel_.screen().width();
        const auto rows = kernel_.screen().height();
        const auto cell_x = std::min(columns - 1, static_cast<std::size_t>(event.mouse_x) * columns / client_width);
        const auto cell_y = std::min(rows - 1, static_cast<std::size_t>(event.mouse_y) * rows / client_height);

        std::uint32_t buttons = 0;
        if (event.button_down)
        {
            switch (event.button)
            {
            case window_input_event::mouse_button::left:
                buttons = 0x0001;
                break;
            case window_input_event::mouse_button::right:
                buttons = 0x0002;
                break;
            case window_input_event::mouse_button::middle:
                buttons = 0x0004;
                break;
            }
        }

        if (vt_mouse_active())
        {
            push_vt_mouse(static_cast<int>(cell_x), static_cast<int>(cell_y), buttons, event.moved, false, 0);
            return;
        }

        kernel_.input().push(consoleinput::input_event{
            .type = consoleinput::input_event_type::mouse,
            .mouse = consoleinput::mouse_event{
                .x = static_cast<std::int32_t>(cell_x),
                .y = static_cast<std::int32_t>(cell_y),
                .button_state = buttons,
                .event_flags = event.moved ? 0x0001U : 0U,
            },
        });
        input_event_.set();
    }

    void update_scrollbar_hover(const window_input_event &event)
    {
        bool hovered = false;
        RECT client{};
        const auto width = (::GetClientRect(window_.handle(), &client) == TRUE) ? client.right - client.left : 0;
        if (kernel_.screen().history_size() != 0 && !kernel_.screen().alternate_active() && width > 0)
        {
            hovered = event.mouse_x >= 0 && event.mouse_y >= 0 &&
                      event.mouse_x >= width - 20 && event.mouse_y < client.bottom;
        }
        if (dragging_scrollbar_)
        {
            hovered = true;
        }
        if (hovered != scrollbar_hovered_)
        {
            scrollbar_hovered_ = hovered;
            LOG2("scrollbar hover=%d x=%d width=%d", hovered ? 1 : 0, event.mouse_x, width);
            submit_view();
        }
    }

    enum class scroll_repeat_action
    {
        none,
        line_up,
        line_down,
        page_up,
        page_down,
    };

    void start_scroll_repeat(scroll_repeat_action action)
    {
        repeat_action_ = action;
        repeat_started_ = ::GetTickCount64();
        if (repeat_timer_ == 0)
        {
            repeat_timer_ = ::SetTimer(window_.handle(), 1, 80, nullptr);
        }
    }

    void stop_scroll_repeat()
    {
        repeat_action_ = scroll_repeat_action::none;
        if (repeat_timer_ != 0)
        {
            (void)::KillTimer(window_.handle(), repeat_timer_);
            repeat_timer_ = 0;
        }
    }

    bool handle_scroll_timer()
    {
        if (repeat_action_ == scroll_repeat_action::none ||
            kernel_.screen().alternate_active() ||
            ::GetTickCount64() - repeat_started_ < 400)
        {
            return false;
        }
        switch (repeat_action_)
        {
        case scroll_repeat_action::line_up:
            renderer_.scroll_by_rows(1.0);
            return true;
        case scroll_repeat_action::line_down:
            renderer_.scroll_by_rows(-1.0);
            return true;
        case scroll_repeat_action::page_up:
            renderer_.scroll_by_rows(static_cast<double>(std::max<std::size_t>(renderer_.grid_rows(), 1)));
            return true;
        case scroll_repeat_action::page_down:
            renderer_.scroll_by_rows(-static_cast<double>(std::max<std::size_t>(renderer_.grid_rows(), 1)));
            return true;
        default:
            return false;
        }
    }

    bool handle_scrollbar_mouse(const window_input_event &event)
    {
        if (kernel_.screen().alternate_active())
        {
            dragging_scrollbar_ = false;
            scrollbar_focused_ = false;
            stop_scroll_repeat();
            return false;
        }
        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE || client.bottom <= 0 || client.right <= 0)
        {
            dragging_scrollbar_ = false;
            return false;
        }
        const auto history = kernel_.screen().history_size();
        if (event.button == window_input_event::mouse_button::left && !event.moved && !event.button_down)
        {
            renderer_.set_scrollbar_arrow_pressed(-1);
            stop_scroll_repeat();
        }
        if (history == 0)
        {
            dragging_scrollbar_ = false;
            if (event.button == window_input_event::mouse_button::left && !event.moved && event.button_down)
            {
                scrollbar_focused_ = false;
            }
            return false;
        }
        if (event.wheel_delta != 0)
        {
            return false;
        }

        const auto scale = static_cast<float>(::GetDpiForWindow(window_.handle())) / 96.0f;
        const auto width = static_cast<float>(client.right - client.left);
        const auto height = static_cast<float>(client.bottom);
        const auto bar_width = scrollbar::default_width * scale;
        const auto rows = std::max<std::size_t>(renderer_.grid_rows(), 1);
        const auto scroll_row = std::min(renderer_.scroll_row(), history);
        const auto top = static_cast<double>(history - scroll_row);
        const scrollbar::state state{history + rows, rows, top};
        const auto geometry = scrollbar::compute(width - bar_width, 0.0f, bar_width, height, state,
                                                 scrollbar::track_inset * scale);
        const auto mouse_x = static_cast<float>(event.mouse_x);
        const auto mouse_y = static_cast<float>(event.mouse_y);
        const auto hit = scrollbar::hit_test(geometry, mouse_x, mouse_y);
        const bool over = hit != scrollbar::hit_target::none;

        if (event.button == window_input_event::mouse_button::left && !event.moved && event.button_down)
        {
            if (!over)
            {
                scrollbar_focused_ = false;
                dragging_scrollbar_ = false;
                stop_scroll_repeat();
                return false;
            }
            scrollbar_focused_ = true;
            if (hit == scrollbar::hit_target::thumb)
            {
                dragging_scrollbar_ = true;
                drag_last_y_ = event.mouse_y;
                stop_scroll_repeat();
                return true;
            }
            if (hit == scrollbar::hit_target::arrow_up)
            {
                renderer_.set_scrollbar_arrow_pressed(0);
                renderer_.scroll_by_rows(1.0);
                start_scroll_repeat(scroll_repeat_action::line_up);
                return true;
            }
            if (hit == scrollbar::hit_target::arrow_down)
            {
                renderer_.set_scrollbar_arrow_pressed(1);
                renderer_.scroll_by_rows(-1.0);
                start_scroll_repeat(scroll_repeat_action::line_down);
                return true;
            }
            if (event.shift)
            {
                const auto travel = std::max(1.0f, geometry.track_height - geometry.thumb_height);
                const auto fraction = std::clamp((mouse_y - geometry.track_y - geometry.thumb_height * 0.5f) / travel,
                                                 0.0f, 1.0f);
                const auto jump_top = static_cast<double>(fraction) * static_cast<double>(history);
                const auto jump_row = static_cast<std::size_t>(std::llround(static_cast<double>(history) - jump_top));
                renderer_.set_scroll_row(std::min(jump_row, history));
                stop_scroll_repeat();
                return true;
            }
            if (hit == scrollbar::hit_target::above_thumb)
            {
                renderer_.scroll_by_rows(static_cast<double>(rows));
                start_scroll_repeat(scroll_repeat_action::page_up);
                return true;
            }
            if (hit == scrollbar::hit_target::below_thumb)
            {
                renderer_.scroll_by_rows(-static_cast<double>(rows));
                start_scroll_repeat(scroll_repeat_action::page_down);
                return true;
            }
            return true;
        }

        if (dragging_scrollbar_)
        {
            if (!event.button_down)
            {
                dragging_scrollbar_ = false;
                update_scrollbar_hover(event);
            }
            else if (event.moved)
            {
                const auto delta = drag_last_y_ - event.mouse_y;
                drag_last_y_ = event.mouse_y;
                if (delta != 0)
                {
                    renderer_.scroll_by_drag_pixels(delta);
                }
            }
            return true;
        }
        return over;
    }

    bool handle_scrollbar_key(const window_input_event &event)
    {
        if (!scrollbar_focused_ || event.control || event.alt ||
            kernel_.screen().history_size() == 0 || kernel_.screen().alternate_active())
        {
            return false;
        }
        const auto rows = static_cast<double>(std::max<std::size_t>(renderer_.grid_rows(), 1));
        switch (event.character)
        {
        case VK_UP:
            renderer_.scroll_by_rows(1.0);
            return true;
        case VK_DOWN:
            renderer_.scroll_by_rows(-1.0);
            return true;
        case VK_PRIOR:
            renderer_.scroll_by_rows(rows);
            return true;
        case VK_NEXT:
            renderer_.scroll_by_rows(-rows);
            return true;
        case VK_HOME:
            renderer_.set_scroll_row(kernel_.screen().history_size());
            return true;
        case VK_END:
            renderer_.set_scroll_row(0);
            return true;
        default:
            return false;
        }
    }

    void update_selection(const window_input_event &event)
    {
        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == FALSE)
        {
            return;
        }
        const auto client_width = static_cast<std::size_t>(client.right - client.left);
        const auto client_height = static_cast<std::size_t>(client.bottom - client.top);
        if (client_width == 0 || client_height == 0)
        {
            return;
        }

        const auto columns = kernel_.screen().width();
        const auto rows = kernel_.screen().height();
        const auto mouse_x = static_cast<std::size_t>(std::max<int>(0, event.mouse_x));
        const auto mouse_y = static_cast<std::size_t>(std::max<int>(0, event.mouse_y));
        const auto scale = static_cast<float>(::GetDpiForWindow(window_.handle())) / 96.0f;
        const auto content_width =
            std::max(1.0f, static_cast<float>(client_width) - scrollbar::default_width * scale);
        const auto cell_x =
            std::min(columns - 1, static_cast<std::size_t>(static_cast<float>(mouse_x) *
                                                          static_cast<float>(columns) / content_width));
        const auto cell_y = std::min(rows - 1, mouse_y * rows / client_height);
        const auto presented = renderer_.presented_scroll();
        const auto scroll_row = std::min(presented.row, presented.history);
        const auto view_top = presented.history - scroll_row;
        const auto virtual_y = std::min(presented.history + rows - 1, view_top + cell_y);

        if (event.button_down && !event.moved && !selecting_)
        {
            const auto now = ::GetTickCount64();
            const bool same = cell_x == last_click_x_ && cell_y == last_click_y_ &&
                              now - last_click_time_ <= static_cast<std::uint64_t>(::GetDoubleClickTime());
            click_count_ = same ? click_count_ + 1 : 1;
            last_click_time_ = now;
            last_click_x_ = cell_x;
            last_click_y_ = cell_y;
            if (click_count_ == 2)
            {
                select_word(cell_x, virtual_y);
                return;
            }
            if (click_count_ >= 3)
            {
                virtual_selection_ = {.active = true,
                                      .mode = screen::selection_mode::line,
                                      .anchor_x = 0,
                                      .anchor_y = virtual_y,
                                      .caret_x = columns - 1,
                                      .caret_y = virtual_y};
                sync_selection_to_kernel();
                click_count_ = 0;
                return;
            }
            virtual_selection_ = {.active = true,
                                  .mode = screen::selection_mode::text,
                                  .anchor_x = cell_x,
                                  .anchor_y = virtual_y,
                                  .caret_x = cell_x,
                                  .caret_y = virtual_y};
            selecting_ = true;
        }
        if (!event.button_down)
        {
            selecting_ = false;
            if (virtual_selection_.active && virtual_selection_.anchor_x == virtual_selection_.caret_x &&
                virtual_selection_.anchor_y == virtual_selection_.caret_y)
            {
                virtual_selection_ = {};
                sync_selection_to_kernel();
            }
        }
        if (selecting_)
        {
            virtual_selection_ = {.active = true,
                                  .mode = screen::selection_mode::text,
                                  .anchor_x = virtual_selection_.anchor_x,
                                  .anchor_y = virtual_selection_.anchor_y,
                                  .caret_x = cell_x,
                                  .caret_y = virtual_y};
            sync_selection_to_kernel();
        }
    }

    void sync_selection_to_kernel()
    {
        const auto history = kernel_.screen().history_size();
        if (virtual_selection_.active && virtual_selection_.anchor_y >= history &&
            virtual_selection_.caret_y >= history)
        {
            kernel_.state().set_selection(virtual_selection_.anchor_x,
                                          virtual_selection_.anchor_y - history,
                                          virtual_selection_.caret_x,
                                          virtual_selection_.caret_y - history,
                                          virtual_selection_.mode);
        }
        else
        {
            kernel_.state().clear_selection();
        }
    }

    void deliver_ctrl_event(DWORD event) noexcept
    {
        (void)pump_.cancel_pending_api();
        coreio::ctrl_delivery delivery;
        for (const auto process : kernel_.processes().processes())
        {
            delivery.deliver(static_cast<DWORD>(static_cast<std::uint32_t>(process)), event, window_.handle());
        }
    }

    void select_word(std::size_t x, std::size_t virtual_y)
    {
        const auto columns = kernel_.screen().width();
        const auto history = kernel_.screen().history_size();
        const auto cell_at = [&](std::size_t column) {
            if (virtual_y < history)
            {
                const auto line = kernel_.screen().history_line(virtual_y);
                return column < line.size() ? line[column] : screen::cell::blank(screen::default_cell_style);
            }
            return kernel_.screen().at(column, virtual_y - history);
        };
        const auto is_word = [&](std::size_t column) {
            const auto cell = cell_at(column);
            return !cell.is_blank() && cell.primary() != u' ';
        };
        if (!is_word(x))
        {
            return;
        }
        auto begin = x;
        auto end = x;
        while (begin > 0 && is_word(begin - 1))
        {
            --begin;
        }
        while (end + 1 < columns && is_word(end + 1))
        {
            ++end;
        }
        virtual_selection_ = {.active = true,
                              .mode = screen::selection_mode::text,
                              .anchor_x = begin,
                              .anchor_y = virtual_y,
                              .caret_x = end,
                              .caret_y = virtual_y};
        sync_selection_to_kernel();
    }

    bool copy_selection()
    {
        if (!kernel_.state().selection().active)
        {
            return false;
        }
        std::u16string text;
        kernel_.state().selected_text_into(kernel_.screen(), text);
        if (text.empty())
        {
            return false;
        }
        return clipboard_.copy_text(window_.handle(), text);
    }

    void paste_clipboard()
    {
        const auto text = clipboard_.read_text(window_.handle(), kernel_.screen().width() * kernel_.screen().height(),
                                              false);
        if (!text)
        {
            return;
        }
        kernel_.state().clear_selection();
        for (const auto character : *text)
        {
            kernel_.input().push(consoleinput::input_event{
                .type = consoleinput::input_event_type::key,
                .key = consoleinput::key_from_text_character(character),
            });
        }
        input_event_.set();
    }

    void submit_view()
    {
        const bool alternate = kernel_.screen().alternate_active();
        if (alternate != alternate_active_)
        {
            alternate_active_ = alternate;
            renderer_.set_scroll_row(0);
            scrollbar_hovered_ = false;
            scrollbar_focused_ = false;
            dragging_scrollbar_ = false;
            stop_scroll_repeat();
        }
        auto view = capture_renderer_view(kernel_, std::u16string_view{composition_.data(), composition_.size()},
                                          focused_, false,
                                          virtual_selection_.active ? &virtual_selection_ : nullptr);
        const bool text_changed = view.dirty_full || !view.dirty_rows.empty();
        view.set_scrollbar_hovered(scrollbar_hovered_);
        renderer_.submit(std::move(view));

        if (config_.accessibility.uia_enable && (text_changed || !uia_text_initialized_))
        {
            auto document = capture_renderer_view(kernel_, std::u16string_view{composition_.data(), composition_.size()}, focused_, false);
            document.set_scrollbar_hovered(scrollbar_hovered_);
            {
                std::unique_lock<win32::srwlock> lock{uia_mutex_};
                uia_view_ = std::move(document);
            }
            uia_text_initialized_ = true;
            if (uia_events_)
            {
                (void)uia_events_->NotifyTextChanged();
            }
        }
        kernel_.screen().clear_damage();

        RECT client{};
        if (::GetClientRect(window_.handle(), &client) == TRUE && kernel_.screen().width() > 0 &&
            kernel_.screen().height() > 0)
        {
            const auto cell_width = static_cast<LONG>(client.right - client.left) /
                                    static_cast<LONG>(kernel_.screen().width());
            const auto cell_height = static_cast<LONG>(client.bottom - client.top) /
                                     static_cast<LONG>(kernel_.screen().height());
            const auto cursor = kernel_.state().cursor();
            RECT caret{static_cast<LONG>(cursor.x) * cell_width, static_cast<LONG>(cursor.y) * cell_height,
                       static_cast<LONG>(cursor.x + 1) * cell_width, static_cast<LONG>(cursor.y + 1) * cell_height};
            window_.set_caret_rect(caret);
        }
    }

    void stop_components() noexcept
    {
        if (stopped_)
        {
            return;
        }
        stopped_ = true;
        if (transport_stop_.valid())
        {
            (void)::SetEvent(transport_stop_.get());
        }
        if (uia_provider_)
        {
            (void)::UiaDisconnectProvider(uia_provider_.get());
            ::UiaDisconnectAllProviders();
            window_.set_uia_root(nullptr);
            uia_provider_ = nullptr;
            uia_events_ = nullptr;
        }
        server_.stop_and_join();
        
        renderer_.stop();
        
        window_.stop_tsf();        
        window_.stop_and_join();
        
    }

    Transport &transport_;
    corehost::console::console_kernel kernel_;
    corehost::console::console_kernel_ingress kernel_ingress_;
    corehost::conpty::console_connection_ingress connection_;
    corehost::conpty::console_raw_ingress raw_;
    corehost::conpty::console_server_ingress server_ingress_;
    coreio::condrv_server_source<Transport> server_;
    corehost::conpty::console_server_frame_pump pump_;
    win32::handle_view server_handle_;
    win32::handle_view transport_stop_;
    real_window_source window_;
    corehost_config config_;
    renderer_view uia_view_{1, 1};
    win32::srwlock uia_mutex_;
    winrt::com_ptr<IRawElementProviderSimple> uia_provider_;
    winrt::com_ptr<IUiaEvents> uia_events_;
    window_clipboard clipboard_;
    std::size_t last_click_x_{};
    std::size_t last_click_y_{};
    std::uint64_t last_click_time_{};
    int click_count_{};
    screen::selection_range virtual_selection_{};
    bool selecting_{};
    bool focused_{true};
    bool alternate_active_{};
    bool scrollbar_hovered_{};
    bool scrollbar_focused_{};
    bool dragging_scrollbar_{};
    int drag_last_y_{};
    scroll_repeat_action repeat_action_{scroll_repeat_action::none};
    UINT_PTR repeat_timer_{};
    ULONGLONG repeat_started_{};
    win32::event input_space_{win32::create_tag, true, false};
    win32::event input_event_{win32::create_tag, true, false};
    renderer_view_worker renderer_;
    utility::raw_u16buffer composition_;
    win32::event quit_{win32::create_tag, true, false};
    bool stopped_{};
    bool uia_text_initialized_{};
};

} // namespace corehost::window