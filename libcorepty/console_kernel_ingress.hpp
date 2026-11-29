#pragma once

#include "console_kernel.hpp"
#include "key_map.hpp"

#include "apply.hpp"
#include "vt_parser.hpp"
#include "vtstate.hpp"
#include "terminal_response.hpp"

#include <cstddef>
#include <span>
#include <cstdint>
#include <string_view>

namespace corehost::console
{

// Kernel-side ingress for decoded ConPTY input. It owns the VT parser state
// that used to live in corepty::session, but never touches HWND, pty handles,
// terminal_writer, or the old session.
class console_kernel_ingress final
{
  public:
    explicit console_kernel_ingress(console_kernel &kernel,
                                    screen::text_measurement measurement = screen::default_text_measurement,
                                    bool ambiguous_is_wide = false) noexcept
        : kernel_{kernel}, parser_{raw_}
    {
        kernel_.state().measurement = measurement;
        kernel_.state().ambiguous_is_wide = ambiguous_is_wide;
        kernel_.api().set_text_writer(&console_kernel_ingress::write_text_callback, this);
    }

    console_kernel_ingress(const console_kernel_ingress &) = delete;
    console_kernel_ingress &operator=(const console_kernel_ingress &) = delete;

    void feed_input(std::u16string_view input, bool raw_passthrough = false)
    {
        while (!input.empty())
        {
            const auto result = parser_.parse(input);
            input.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                break;
            }
            consume(result, true, raw_passthrough);
            parser_.reset();
        }
    }

    [[nodiscard]] bool handle_api(coreio::io_msg &message)
    {
        return kernel_.api().handle(message);
    }

    [[nodiscard]] bool pending_api() const noexcept
    {
        return kernel_.api().has_pending_read();
    }

    [[nodiscard]] bool cancel_api(coreio::io_msg &message) noexcept
    {
        return kernel_.api().cancel_cooked_read(message);
    }

    std::size_t write_raw(std::span<const char> bytes)
    {
        if (bytes.empty())
        {
            return 0;
        }

        const auto code_page = kernel_.state().output_code_page;
        text_.resize(bytes.size());
        const auto units = ::MultiByteToWideChar(code_page, 0, bytes.data(), static_cast<int>(bytes.size()),
                                                  reinterpret_cast<LPWSTR>(text_.data()), static_cast<int>(text_.size()));
        if (units <= 0)
        {
            text_.clear();
            return 0;
        }
        text_.resize(static_cast<std::size_t>(units));

        auto input = std::u16string_view{text_};
        while (!input.empty())
        {
            const auto result = parser_.parse(input);
            input.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                break;
            }
            if (respond_terminal_query(result))
            {
                parser_.reset();
                continue;
            }
            if ((result.id == vtparser::vt_message_id::apc_sequence || result.id == vtparser::vt_message_id::dcs_sequence) &&
                applier_.apply_image(result.raw_sequence, kernel_.screen(), kernel_.state()))
            {
                parser_.reset();
                continue;
            }
            (void)vtstate::apply(result.id, result.message, kernel_.screen(), kernel_.state(), applier_);
            parser_.reset();
        }
        return units;
    }

    std::size_t write_text(std::u16string_view input) noexcept
    {
        LOG2("write_text attrs=%04x style=%u len=%zu", kernel_.state().default_attributes,
             static_cast<unsigned>(kernel_.state().default_style), input.size());
        const auto size = input.size();
        auto remaining = input;
        while (!remaining.empty())
        {
            const auto result = parser_.parse(remaining);
            remaining.remove_prefix(result.consumed);
            if (result.id == vtparser::vt_message_id::continue_)
            {
                break;
            }
            if (respond_terminal_query(result))
            {
                parser_.reset();
                continue;
            }
            if ((result.id == vtparser::vt_message_id::apc_sequence || result.id == vtparser::vt_message_id::dcs_sequence) &&
                applier_.apply_image(result.raw_sequence, kernel_.screen(), kernel_.state()))
            {
                parser_.reset();
                continue;
            }
            (void)vtstate::apply(result.id, result.message, kernel_.screen(), kernel_.state(), applier_);
            parser_.reset();
        }
        return size;
    }

    void apply_resize(std::uint16_t width, std::uint16_t height)
    {
        if (width == 0 || height == 0)
        {
            return;
        }

        auto &screen = kernel_.screen();
        auto &state = kernel_.state();
        const auto old_cursor = state.cursor();
        screen::coord cursor{static_cast<std::int32_t>(old_cursor.x), static_cast<std::int32_t>(old_cursor.y)};
        state.resize(width, height);
        screen.resize(width, height, state.default_style, true, &cursor);
        screen.set_viewport(screen::rect{0, 0, width - 1, height - 1});
        state.set_cursor(static_cast<std::size_t>(cursor.x), static_cast<std::size_t>(cursor.y));
    }

    void clear()
    {
        kernel_.screen().clear(kernel_.state().default_style);
        kernel_.state().set_cursor(0, 0);
    }

  private:
    [[nodiscard]] bool respond_terminal_query(const vtparser::vt_parse_result &result)
    {
        std::u16string response;
        if (!vtstate::append_terminal_response(result.id, kernel_.state(), response))
        {
            return false;
        }
        consoleinput::input_event event{};
        event.type = consoleinput::input_event_type::text;
        event.text = std::move(response);
        const auto size = event.text.size();
        kernel_.input().push(std::move(event));
        LOG2("terminal response id=%d size=%zu", static_cast<int>(result.id), size);
        return true;
    }

    static std::size_t write_text_callback(void *context, std::u16string_view text) noexcept
    {
        return static_cast<console_kernel_ingress *>(context)->write_text(text);
    }

    [[nodiscard]] static std::u16string_view vt_input_sequence(consoleinput::virtual_key key) noexcept
    {
        switch (key)
        {
        case consoleinput::virtual_key::f1:
            return u"\x1bOP";
        case consoleinput::virtual_key::f2:
            return u"\x1bOQ";
        case consoleinput::virtual_key::f3:
            return u"\x1bOR";
        case consoleinput::virtual_key::f4:
            return u"\x1bOS";
        case consoleinput::virtual_key::f5:
            return u"\x1b[15~";
        case consoleinput::virtual_key::f6:
            return u"\x1b[17~";
        case consoleinput::virtual_key::f7:
            return u"\x1b[18~";
        case consoleinput::virtual_key::f8:
            return u"\x1b[19~";
        case consoleinput::virtual_key::f9:
            return u"\x1b[20~";
        case consoleinput::virtual_key::f10:
            return u"\x1b[21~";
        case consoleinput::virtual_key::f11:
            return u"\x1b[23~";
        case consoleinput::virtual_key::f12:
            return u"\x1b[24~";
        case consoleinput::virtual_key::up:
            return u"\x1b[A";
        case consoleinput::virtual_key::down:
            return u"\x1b[B";
        case consoleinput::virtual_key::right:
            return u"\x1b[C";
        case consoleinput::virtual_key::left:
            return u"\x1b[D";
        case consoleinput::virtual_key::home:
            return u"\x1b[H";
        case consoleinput::virtual_key::end:
            return u"\x1b[F";
        case consoleinput::virtual_key::insert:
            return u"\x1b[2~";
        case consoleinput::virtual_key::del:
            return u"\x1b[3~";
        case consoleinput::virtual_key::page_up:
            return u"\x1b[5~";
        case consoleinput::virtual_key::page_down:
            return u"\x1b[6~";
        default:
            return {};
        }
    }

    [[nodiscard]] static bool is_terminal_response(vtparser::vt_message_id id) noexcept
    {
        switch (id)
        {
        case vtparser::vt_message_id::device_attributes:
        case vtparser::vt_message_id::cpr_response:
        case vtparser::vt_message_id::set_palette_color:
        case vtparser::vt_message_id::set_window_title:
        case vtparser::vt_message_id::unknown_sequence:
            return true;
        default:
            return false;
        }
    }

    void push_key(consoleinput::key_event key)
    {
        kernel_.input().push(consoleinput::input_event{consoleinput::input_event_type::key, key});
    }

    void consume(const vtparser::vt_parse_result &result, bool input_direction, bool raw_passthrough)
    {
        auto &input = kernel_.input();
        auto &screen = kernel_.screen();
        auto &state = kernel_.state();

        if (input_direction && result.id == vtparser::vt_message_id::win32_input_key)
        {
            if (const auto key = consoleinput::key_from_message(result.id, result.message); key.has_value())
            {
                if (key->character == 0 && (raw_passthrough || screen.alternate_active()))
                {
                    if (key->key_down)
                    {
                        for (const auto ch : vt_input_sequence(key->key))
                        {
                            input.push(consoleinput::input_event{consoleinput::input_event_type::key,
                                                                 consoleinput::key_from_character(ch, true)});
                        }
                    }
                    return;
                }
                input.push(consoleinput::input_event{consoleinput::input_event_type::key, *key});
            }
            return;
        }

        if (input_direction && is_terminal_response(result.id))
        {
            consoleinput::input_event event{};
            event.type = consoleinput::input_event_type::text;
            event.text = result.raw_sequence;
            input.push(std::move(event));
            return;
        }

        if (input_direction && raw_passthrough && !result.raw_sequence.empty())
        {
            for (const auto ch : result.raw_sequence)
            {
                input.push(consoleinput::input_event{consoleinput::input_event_type::key,
                                                     consoleinput::key_from_character(ch, true)});
                input.push(consoleinput::input_event{consoleinput::input_event_type::key,
                                                     consoleinput::key_from_character(ch, false)});
            }
            return;
        }

        if (const auto key = consoleinput::key_from_message(result.id, result.message); key.has_value())
        {
            input.push(consoleinput::input_event{consoleinput::input_event_type::key, *key});
        }

        if (input_direction)
        {
            if (const auto mouse = consoleinput::mouse_from_message(result.id, result.message, &mouse_button_state_);
                mouse.has_value() && state.mouse_tracking())
            {
                if (screen.alternate_active())
                {
                    for (const auto ch : result.raw_sequence)
                    {
                        input.push(consoleinput::input_event{consoleinput::input_event_type::key,
                                                             consoleinput::key_from_character(ch, true)});
                    }
                    return;
                }
                consoleinput::input_event event{consoleinput::input_event_type::mouse};
                event.mouse = *mouse;
                input.push(std::move(event));
                return;
            }
        }

        if (input_direction)
        {
            consoleinput::virtual_key arrow_key{};
            bool has_arrow = false;
            switch (result.id)
            {
            case vtparser::vt_message_id::cursor_up:
                arrow_key = consoleinput::virtual_key::up;
                has_arrow = true;
                break;
            case vtparser::vt_message_id::cursor_down:
                arrow_key = consoleinput::virtual_key::down;
                has_arrow = true;
                break;
            case vtparser::vt_message_id::cursor_backward:
                arrow_key = consoleinput::virtual_key::left;
                has_arrow = true;
                break;
            case vtparser::vt_message_id::cursor_forward:
                arrow_key = consoleinput::virtual_key::right;
                has_arrow = true;
                break;
            case vtparser::vt_message_id::cursor_position:
                if (result.message.payload.position.row == 1 && result.message.payload.position.col == 1)
                {
                    arrow_key = consoleinput::virtual_key::home;
                    has_arrow = true;
                }
                break;
            case vtparser::vt_message_id::cursor_prev_line:
                arrow_key = consoleinput::virtual_key::end;
                has_arrow = true;
                break;
            default:
                break;
            }
            if (has_arrow)
            {
                push_key(consoleinput::key_event{.key = arrow_key});
                return;
            }
        }

        if (input_direction)
        {
            char16_t control = 0;
            bool has_control = false;
            switch (result.id)
            {
            case vtparser::vt_message_id::char_control:
            case vtparser::vt_message_id::char_sub:
            case vtparser::vt_message_id::char_nul:
                control = static_cast<char16_t>(result.message.payload.count.value);
                has_control = true;
                break;
            case vtparser::vt_message_id::char_esc:
                control = 0x1B;
                has_control = true;
                break;
            case vtparser::vt_message_id::carriage_return:
            case vtparser::vt_message_id::line_feed:
                control = 0x0D;
                has_control = true;
                break;
            case vtparser::vt_message_id::cursor_forward_tab:
                control = 0x09;
                has_control = true;
                break;
            case vtparser::vt_message_id::char_backspace:
                control = 0x08;
                has_control = true;
                break;
            case vtparser::vt_message_id::char_del:
                control = 0x7F;
                has_control = true;
                break;
            default:
                break;
            }
            if (has_control)
            {
                push_key(consoleinput::key_from_character(control, true));
                push_key(consoleinput::key_from_character(control, false));
                return;
            }
        }

        if (input_direction &&
            (result.id == vtparser::vt_message_id::continue_text || result.id == vtparser::vt_message_id::text))
        {
            consoleinput::input_event event{};
            event.type = consoleinput::input_event_type::text;
            event.text = vtparser::raw_u16string{result.message.payload.text};
            input.push(std::move(event));
            return;
        }

        if ((result.id == vtparser::vt_message_id::apc_sequence || result.id == vtparser::vt_message_id::dcs_sequence) &&
            applier_.apply_image(result.raw_sequence, screen, state))
        {
            return;
        }

        (void)vtstate::apply(result.id, result.message, screen, state, applier_);
    }

    console_kernel &kernel_;
    vtparser::raw_u16buffer raw_;
    vtparser::vt_parser parser_;
    vtstate::state_applier applier_;
    vtparser::raw_u16string text_;
    std::uint32_t mouse_button_state_{};
};

} // namespace corehost::console