#pragma once

#include "console_kernel.hpp"
#include "deque.hpp"
#include "line_editor.hpp"

#include <Windows.h>

#include <array>
#include <cstddef>
#include <span>

namespace corehost::conpty
{

// Raw input engine, initially limited to the non-cooked byte path. Cooked line
// editing and pending server reads are intentionally not faked here.
class console_raw_ingress final
{
  public:
    explicit console_raw_ingress(console::console_kernel &kernel) noexcept : kernel_{kernel}
    {
    }

    console_raw_ingress(const console_raw_ingress &) = delete;
    console_raw_ingress &operator=(const console_raw_ingress &) = delete;

    [[nodiscard]] std::size_t read(std::span<char> output)
    {
        ingest();
        const auto count = std::min(output.size(), raw_.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            output[i] = raw_.front();
            raw_.pop_front();
        }
        if (count == 0)
        {
            read_pending_ = true;
        }
        else
        {
            read_pending_ = false;
        }
        return count;
    }

    [[nodiscard]] bool read_pending() const noexcept
    {
        return read_pending_;
    }

    void cancel_pending() noexcept
    {
        read_pending_ = false;
    }

    [[nodiscard]] bool pending() const noexcept
    {
        return !raw_.empty();
    }

    void on_input_eof() noexcept
    {
        eof_ = true;
    }

    [[nodiscard]] bool take_alerted() noexcept
    {
        const auto value = alerted_;
        alerted_ = false;
        return value;
    }

    [[nodiscard]] bool eof() const noexcept
    {
        return eof_ && raw_.empty();
    }

  private:
    void append_utf8(char16_t character)
    {
        const auto value = static_cast<unsigned>(character);
        if (value < 0x80)
        {
            raw_.push_back(static_cast<char>(value));
        }
        else if (value < 0x800)
        {
            raw_.push_back(static_cast<char>(0xC0 | (value >> 6)));
            raw_.push_back(static_cast<char>(0x80 | (value & 0x3F)));
        }
        else
        {
            raw_.push_back(static_cast<char>(0xE0 | (value >> 12)));
            raw_.push_back(static_cast<char>(0x80 | ((value >> 6) & 0x3F)));
            raw_.push_back(static_cast<char>(0x80 | (value & 0x3F)));
        }
    }

    void append_line_bytes()
    {
        const auto text = line_.text();
        for (const auto character : text)
        {
            append_utf8(character);
        }
        raw_.push_back('\r');
        raw_.push_back('\n');
        line_.reset();
    }

    void cooked_event(const consoleinput::input_event &event)
    {
        if (event.type == consoleinput::input_event_type::text)
        {
            for (const auto character : event.text)
            {
                if (character == u'\r' || character == u'\n')
                {
                    append_line_bytes();
                }
                else
                {
                    (void)line_.insert(character);
                }
            }
            return;
        }

        if (event.type != consoleinput::input_event_type::key || !event.key.key_down)
        {
            return;
        }

        switch (event.key.key)
        {
        case consoleinput::virtual_key::left:
            (void)line_.left();
            return;
        case consoleinput::virtual_key::right:
            (void)line_.right();
            return;
        case consoleinput::virtual_key::home:
            (void)line_.home();
            return;
        case consoleinput::virtual_key::end:
            (void)line_.end();
            return;
        case consoleinput::virtual_key::del:
            (void)line_.del();
            return;
        case consoleinput::virtual_key::insert:
            (void)line_.toggle_insert();
            return;
        default:
            break;
        }

        const auto character = event.key.character;
        if (character == 0x0D || character == 0x0A)
        {
            append_line_bytes();
        }
        else if (character == 0x08 || character == 0x7F)
        {
            (void)line_.backspace();
        }
        else if (character == 0x03)
        {
            alerted_ = true;
            line_.reset();
        }
        else if (character == 0x1A)
        {
            eof_ = true;
        }
        else if (character >= 0x20)
        {
            (void)line_.insert(character);
        }
    }

    void ingest()
    {
        std::array<consoleinput::input_event, 128> events{};
        for (;;)
        {
            const auto count = kernel_.input().read_raw(events);
            if (count == 0)
            {
                return;
            }

            const bool line_input = (kernel_.state().input_mode & 0x0002) != 0;
            for (std::size_t i = 0; i < count; ++i)
            {
                if (line_input)
                {
                    cooked_event(events[i]);
                    continue;
                }

                const auto &event = events[i];
                if (event.type == consoleinput::input_event_type::text)
                {
                    for (const auto character : event.text)
                    {
                        append_utf8(character);
                    }
                }
                else if (event.type == consoleinput::input_event_type::key && event.key.key_down &&
                         event.key.character != 0)
                {
                    append_utf8(event.key.character);
                }
            }
        }
    }

    console::console_kernel &kernel_;
    bizwen::deque<char> raw_;
    consoleinput::line_editor line_;
    bool eof_{};
    bool read_pending_{};
    bool alerted_{};
};

} // namespace corehost::conpty