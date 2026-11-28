#pragma once

#include "color_types.hpp"
#include "font_types.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace corehost::window
{
    enum class bell_mode : unsigned char
    {
        off,
        visual,
    };

    enum class client_exit_policy : unsigned char
    {
        keep_open,
        exit_if_never_read_input,
        always_exit,
    };

    enum class cursor_style : unsigned char
    {
        automatic,
        beam,
        block,
        underline,
        double_underline,
        hollow_block,
        vintage,
    };

    enum class scrollbar_visibility : unsigned char
    {
        auto_hide,
        always,
    };

    enum class right_click_action : unsigned char
    {
        automatic,
        copy,
        paste,
        menu,
        none,
    };

    enum class hyperlink_modifier : unsigned char
    {
        none,
        control,
        alt,
        shift,
    };

    enum class copy_line_ending : unsigned char
    {
        crlf,
        lf,
    };

    inline constexpr std::int32_t default_scrollback_lines = 3000;
    inline constexpr copy_line_ending default_copy_line_ending = copy_line_ending::crlf;
    inline constexpr bell_mode default_bell_mode = bell_mode::visual;
    inline constexpr std::uint8_t default_opacity = 255;
    inline constexpr bool default_dark_mode = true;
    inline constexpr client_exit_policy default_exit_policy = client_exit_policy::always_exit;
    struct unicode_range final
    {
        std::uint32_t first{};
        std::uint32_t last{};
    };

    struct font_fallback final
    {
        std::wstring family;
        unicode_range range{0, 0x10FFFF};
    };

    inline constexpr std::uint32_t max_font_fallbacks = 12;

    struct font_fallback_list final
    {
        std::array<font_fallback, max_font_fallbacks> entries{};
        std::uint32_t count{};
    };

    inline font_fallback_list default_font_fallbacks()
    {
        font_fallback_list list;
        list.entries[0] = font_fallback{L"Cascadia Mono"};
        list.count = 1;
        return list;
    }
    inline constexpr float default_font_size_dip = 16.0f;
    inline constexpr cursor_style default_cursor_style = cursor_style::automatic;
    inline constexpr scrollbar_visibility default_scrollbar_visibility = scrollbar_visibility::auto_hide;
    inline constexpr std::uint32_t default_mouse_wheel_lines = 3;
    inline constexpr right_click_action default_right_click_action = right_click_action::automatic;
    inline constexpr bool default_uia_enabled = true;
    inline constexpr bool default_tsf_enabled = true;
    inline constexpr std::uint32_t default_cursor_blink_ms = 530;
    inline constexpr std::uint32_t default_selection_auto_scroll_interval_ms = 40;
    inline constexpr std::uint32_t default_selection_auto_scroll_edge_rows = 1;
    inline constexpr std::uint32_t default_candidate_offset_cells = 2;
    inline constexpr hyperlink_modifier default_hyperlink_modifier = hyperlink_modifier::control;

    enum class backdrop_mode : unsigned char
    {
        none,
        mica,
        acrylic,
    };

    inline constexpr backdrop_mode default_backdrop_mode = backdrop_mode::acrylic;
    inline constexpr console_palette default_palette = console_palette::campbell();
}