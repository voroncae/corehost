#pragma once

#include "config.hpp"
#include "win32/registry_key.hpp"

#include <Windows.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cstdint>
#include <cwchar>
#include <string>
#include <string_view>
#include <utility>

namespace corehost::window
{
using namespace std::string_view_literals;

namespace registry_detail
{
class reader final
{
  public:
    explicit reader(HKEY key) noexcept : key_{key}
    {
    }

    [[nodiscard]] bool dword(std::wstring_view name, std::uint32_t &value) const noexcept
    {
        DWORD type = 0;
        DWORD size = sizeof(DWORD);
        DWORD raw = 0;
        const auto result = ::RegGetValueW(key_, nullptr, name.data(), RRF_RT_REG_DWORD, &type, &raw, &size);
        if (result != ERROR_SUCCESS || type != REG_DWORD || size != sizeof(DWORD))
        {
            return false;
        }
        value = raw;
        return true;
    }

    [[nodiscard]] bool text(std::wstring_view name, std::wstring &value) const noexcept
    {
        DWORD type = 0;
        DWORD size = 0;
        auto result = ::RegGetValueW(key_, nullptr, name.data(), RRF_RT_REG_SZ, &type, nullptr,
                                     &size);
        if (result != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t))
        {
            return false;
        }
        std::wstring buffer(size / sizeof(wchar_t), L'\0');
        result = ::RegGetValueW(key_, nullptr, name.data(), RRF_RT_REG_SZ, &type, buffer.data(),
                                 &size);
        if (result != ERROR_SUCCESS || type != REG_SZ || size < sizeof(wchar_t))
        {
            return false;
        }
        buffer.resize(size / sizeof(wchar_t));
        while (!buffer.empty() && buffer.back() == L'\0')
        {
            buffer.pop_back();
        }
        value = std::move(buffer);
        return true;
    }

    [[nodiscard]] bool boolean(std::wstring_view name, bool &value) const noexcept
    {
        std::uint32_t raw = 0;
        if (!dword(name, raw))
        {
            return false;
        }
        value = raw != 0;
        return true;
    }

    [[nodiscard]] bool float32(std::wstring_view name, float &value) const noexcept
    {
        std::uint32_t raw = 0;
        if (!dword(name, raw))
        {
            return false;
        }
        value = std::bit_cast<float>(raw);
        return true;
    }

    template <typename E, std::size_t N>
    [[nodiscard]] bool enumeration(std::wstring_view name,
                                   const std::array<std::pair<std::wstring_view, E>, N> &values,
                                   E &value) const noexcept
    {
        std::uint32_t numeric = 0;
        const bool numeric_ok = dword(name, numeric);
        std::wstring text_value;
        const bool text_ok = !numeric_ok && text(name, text_value);
        if (!numeric_ok && !text_ok)
        {
            return false;
        }
        for (const auto &[key, candidate] : values)
        {
            if (numeric_ok)
            {
                if (static_cast<std::uint32_t>(candidate) == numeric)
                {
                    value = candidate;
                    return true;
                }
            }
            else if (text_value == key)
            {
                value = candidate;
                return true;
            }
        }
        return false;
    }

  private:
    HKEY key_{};
};

inline bool read_signed(const reader &source, std::wstring_view name, std::int32_t &target) noexcept
{
    std::uint32_t bits = 0;
    if (!source.dword(name, bits))
    {
        return false;
    }
    target = std::bit_cast<std::int32_t>(bits);
    return true;
}

inline void copy_color(const reader &source, std::wstring_view name, console_color &target) noexcept
{
    std::uint32_t raw = 0;
    if (!source.dword(name, raw))
    {
        return;
    }
    target = console_color{static_cast<std::uint8_t>((raw >> 16) & 0xFF), static_cast<std::uint8_t>((raw >> 8) & 0xFF),
                           static_cast<std::uint8_t>(raw & 0xFF)};
}

inline void read_axes(const reader &source, std::wstring_view prefix,
                      std::array<uitext::font_axis, 5> &axes) noexcept
{
    static constexpr std::array<std::wstring_view, 5> names{L"weight", L"width", L"italic", L"slant",
                                                             L"optical_size"};
    std::wstring key{prefix};
    key.reserve(prefix.size() + 16);
    key.push_back(L'.');
    const auto base_size = key.size();
    for (std::size_t index = 0; index < names.size(); ++index)
    {
        key.resize(base_size);
        key.append(names[index]);
        source.float32(key, axes[index].value);
    }
}

inline void read_scheme(const reader &source, std::wstring_view prefix, color_scheme &scheme) noexcept
{
    std::wstring key{prefix};
    key.reserve(prefix.size() + 32);
    const auto make_key = [&](std::wstring_view suffix) -> std::wstring_view {
        key.resize(prefix.size());
        key.append(suffix);
        return key;
    };
    copy_color(source, make_key(L"foreground"), scheme.foreground);
    copy_color(source, make_key(L"background"), scheme.background);
    copy_color(source, make_key(L"selection_background"), scheme.selection_background);
    copy_color(source, make_key(L"underline"), scheme.underline);
    copy_color(source, make_key(L"cursor"), scheme.cursor);
    copy_color(source, make_key(L"hyperlink"), scheme.hyperlink);
    copy_color(source, make_key(L"scrollbar"), scheme.scrollbar);
    copy_color(source, make_key(L"scrollbar_background"), scheme.scrollbar_background);
    source.enumeration(make_key(L"selection_foreground"),
                       std::array{std::pair{L"background"sv, selection_foreground::background},
                                  std::pair{L"reverse"sv, selection_foreground::reverse}},
                       scheme.selection_foreground_mode);
    source.enumeration(make_key(L"cursor_text"),
                       std::array{std::pair{L"background"sv, cursor_text_mode::background},
                                  std::pair{L"reverse"sv, cursor_text_mode::reverse}},
                       scheme.cursor_text);
    source.float32(make_key(L"faint_opacity"), scheme.faint_opacity);
    source.enumeration(make_key(L"palette.faint"),
                       std::array{std::pair{L"blend_background"sv, faint_mode::blend_background},
                                  std::pair{L"alpha"sv, faint_mode::alpha}},
                       scheme.palette.faint);

    static constexpr std::array<std::wstring_view, 16> ansi_names{
        L"black",          L"red",          L"green",          L"yellow",
        L"blue",           L"magenta",      L"cyan",           L"white",
        L"bright_black",   L"bright_red",   L"bright_green",   L"bright_yellow",
        L"bright_blue",    L"bright_magenta", L"bright_cyan",  L"bright_white",
    };
    for (std::size_t index = 0; index < ansi_names.size(); ++index)
    {
        key.resize(prefix.size());
        key.append(L"palette.ansi.");
        key.append(ansi_names[index]);
        copy_color(source, key, scheme.ansi[index]);
    }
    scheme.palette.indexed = scheme.ansi;
    scheme.palette.default_foreground = scheme.foreground;
    scheme.palette.default_background = scheme.background;
}

inline void split_fallbacks(std::wstring_view value, font_fallback_list &list) noexcept
{
    list = {};
    std::size_t start = 0;
    while (start <= value.size() && list.count < max_font_fallbacks)
    {
        const auto end = value.find(L'|', start);
        const auto part = value.substr(start, end == std::wstring_view::npos ? value.size() - start : end - start);
        if (!part.empty())
        {
            auto &entry = list.entries[static_cast<std::size_t>(list.count++)];
            entry.family.assign(part);
        }
        if (end == std::wstring_view::npos)
        {
            break;
        }
        start = end + 1;
    }
}

inline void read_fallbacks(const reader &source, const corehost_config &defaults, font_fallback_list &list) noexcept
{
    std::wstring text;
    if (!source.text(L"font.family_fallback_list", text))
    {
        return;
    }
    split_fallbacks(text, list);
    std::wstring range_key;
    range_key.reserve(64);
    for (std::uint32_t index = 0; index < list.count; ++index)
    {
        auto &entry = list.entries[static_cast<std::size_t>(index)];
        entry.range = defaults.font.family_fallback_list.entries[0].range;
        range_key.assign(entry.family);
        range_key.append(L".range_first");
        std::uint32_t first = 0;
        if (source.dword(range_key, first))
        {
            entry.range.first = first;
        }
        range_key.assign(entry.family);
        range_key.append(L".range_last");
        std::uint32_t last = 0;
        if (source.dword(range_key, last))
        {
            entry.range.last = last;
        }
        if (entry.range.last < entry.range.first)
        {
            entry.range.last = entry.range.first;
        }
    }
}

inline void sync_palette(corehost_config &config) noexcept
{
    const auto dark = theme_is_dark(config.color.mode, config.window.dark_mode);
    config.window.palette = dark ? config.color.dark.palette : config.color.light.palette;
}

// The runtime still consumes legacy window_config fields. Derive those fields
// from the canonical groups first; explicit window.* registry values are then
// applied afterward as overrides.
inline void sync_legacy(corehost_config &config) noexcept
{
    const auto dark = theme_is_dark(config.color.mode, config.window.dark_mode);
    const auto &scheme = dark ? config.color.dark : config.color.light;
    config.window.palette = scheme.palette;
    config.window.font_size_dip = config.font.size;
    config.window.cursor_shape = config.cursor.style;
    config.window.scrollback_lines = config.scrollback.lines;
    config.window.mouse_wheel_lines = config.mouse.scroll_multiplier;
    config.window.right_click = config.mouse.right_click;
    config.window.uia_enabled = config.accessibility.uia_enable;
    config.window.tsf_enabled = config.ime.tsf_enabled;
    config.window.cursor_blink_ms = config.cursor.blink_rate;
    config.window.font_fallbacks = config.font.family_fallback_list;
    config.window.dark_mode = dark;
    config.window.initial_columns = config.console.initial_cols;
    config.window.initial_rows = config.console.initial_rows;
    config.window.candidate_offset_cells = config.ime.candidate_offset_cells;
    config.window.hyperlink = config.hyperlink.modifier;
    config.window.bell = config.bell.mode == bell_mode_full::none ? bell_mode::off : bell_mode::visual;
}
} // namespace registry_detail

inline corehost_config load_config_from_registry() noexcept
{
    const auto defaults = corehost_config{};
    auto config = defaults;
    const auto key = win32::registry_key{win32::open_noexcept, win32::predefined_key::hkcu, L"Software\\Corehost"};
    if (!key.valid())
    {
        return config;
    }
    const auto source = registry_detail::reader{key.get()};

    source.enumeration(L"console.text_measurement",
                       std::array{std::pair{L"console"sv, screen::text_measurement::console},
                                  std::pair{L"graphemes"sv, screen::text_measurement::graphemes},
                                  std::pair{L"wcswidth"sv, screen::text_measurement::wcswidth}},
                       config.console.text_measurement);
    source.dword(L"console.start_acp", config.console.start_acp);
    source.dword(L"console.initial_cols", config.console.initial_cols);
    source.dword(L"console.initial_rows", config.console.initial_rows);
    source.boolean(L"console.ambiguous_is_wide", config.console.ambiguous_is_wide);

    source.enumeration(L"color.dark_light",
                       std::array{std::pair{L"light"sv, theme_mode::light}, std::pair{L"dark"sv, theme_mode::dark},
                                  std::pair{L"auto"sv, theme_mode::auto_mode}},
                       config.color.mode);
    registry_detail::read_scheme(source, L"color.light.", config.color.light);
    registry_detail::read_scheme(source, L"color.dark.", config.color.dark);

    source.float32(L"background.background_opacity", config.background.opacity);
    source.text(L"background.image", config.background.image);
    source.float32(L"background.image_opacity", config.background.image_opacity);

    source.enumeration(L"cursor.style",
                       std::array{std::pair{L"automatic"sv, cursor_style::automatic},
                                  std::pair{L"beam"sv, cursor_style::beam}, std::pair{L"block"sv, cursor_style::block},
                                  std::pair{L"underline"sv, cursor_style::underline},
                                  std::pair{L"double_underline"sv, cursor_style::double_underline},
                                  std::pair{L"hollow_block"sv, cursor_style::hollow_block},
                                  std::pair{L"vintage"sv, cursor_style::vintage}},
                       config.cursor.style);
    source.boolean(L"cursor.blink", config.cursor.blink);
    source.dword(L"cursor.blink_rate", config.cursor.blink_rate);

    registry_detail::read_fallbacks(source, defaults, config.font.family_fallback_list);
    source.float32(L"font.size", config.font.size);
    source.enumeration(L"font.rendering_mode",
                       std::array{std::pair{L"default"sv, uitext::font_rendering_mode::default_mode},
                                  std::pair{L"aliased"sv, uitext::font_rendering_mode::aliased},
                                  std::pair{L"gdi_classic"sv, uitext::font_rendering_mode::gdi_classic},
                                  std::pair{L"gdi_natural"sv, uitext::font_rendering_mode::gdi_natural},
                                  std::pair{L"natural"sv, uitext::font_rendering_mode::natural},
                                  std::pair{L"natural_symmetric"sv, uitext::font_rendering_mode::natural_symmetric},
                                  std::pair{L"outline"sv, uitext::font_rendering_mode::outline}},
                       config.font.rendering_mode);
    source.boolean(L"font.ligatures_enable", config.font.ligatures);
    registry_detail::read_axes(source, L"font.variation", config.font.variation);
    registry_detail::read_axes(source, L"font.variation_bold", config.font.variation_bold);
    registry_detail::read_axes(source, L"font.variation_italic", config.font.variation_italic);
    registry_detail::read_axes(source, L"font.variation_bold_italic", config.font.variation_bold_italic);
    source.enumeration(L"font.antialias",
                       std::array{std::pair{L"grayscale"sv, uitext::font_anti_alias::grayscale},
                                  std::pair{L"cleartype"sv, uitext::font_anti_alias::cleartype}},
                       config.font.anti_alias);
    source.boolean(L"font.color_emoji_enable", config.font.color_emoji);
    source.enumeration(L"font.turning",
                       std::array{std::pair{L"gamma_contrast"sv, font_turning::gamma_contrast},
                                  std::pair{L"gamma"sv, font_turning::gamma},
                                  std::pair{L"contrast"sv, font_turning::contrast},
                                  std::pair{L"none"sv, font_turning::none}},
                       config.font.turning);

    source.boolean(L"text.bold_is_bright", config.text.bold_is_bright);
    source.enumeration(L"text.underline_style",
                       std::array{std::pair{L"none"sv, text_underline_style::none},
                                  std::pair{L"single"sv, text_underline_style::single},
                                  std::pair{L"double"sv, text_underline_style::double_underline},
                                  std::pair{L"curl"sv, text_underline_style::curl},
                                  std::pair{L"dotted"sv, text_underline_style::dotted},
                                  std::pair{L"dashed"sv, text_underline_style::dashed}},
                       config.text.underline);
    source.enumeration(L"text.strikethrough_style",
                       std::array{std::pair{L"none"sv, text_strikethrough_style::none},
                                  std::pair{L"single"sv, text_strikethrough_style::single},
                                  std::pair{L"double"sv, text_strikethrough_style::double_underline}},
                       config.text.strikethrough);
    source.boolean(L"text.blink_enable", config.text.blink_enable);

    source.boolean(L"mouse.hide_while_typing", config.mouse.hide_while_typing);
    source.enumeration(L"mouse.shift_capture",
                       std::array{std::pair{L"never"sv, mouse_shift_capture::never}, std::pair{L"false"sv, mouse_shift_capture::never},
                                  std::pair{L"always"sv, mouse_shift_capture::always}, std::pair{L"true"sv, mouse_shift_capture::always},
                                  std::pair{L"shift"sv, mouse_shift_capture::shift}},
                       config.mouse.shift_capture);
    source.dword(L"mouse.scroll_multiplier", config.mouse.scroll_multiplier);
    source.enumeration(L"mouse.selection_mode",
                       std::array{std::pair{L"line"sv, mouse_selection_mode::line},
                                  std::pair{L"block"sv, mouse_selection_mode::block},
                                  std::pair{L"disable"sv, mouse_selection_mode::disable}},
                       config.mouse.selection_mode);
    source.boolean(L"mouse.selection_copy_on_select", config.mouse.selection_copy_on_select);
    source.boolean(L"mouse.selection_double_click", config.mouse.selection_double_click);
    source.boolean(L"mouse.selection_triple_click", config.mouse.selection_triple_click);
    source.boolean(L"mouse.selection_trim_block", config.mouse.selection_trim_block);
    source.enumeration(L"mouse.right_click_action",
                       std::array{std::pair{L"automatic"sv, right_click_action::automatic},
                                  std::pair{L"copy"sv, right_click_action::copy},
                                  std::pair{L"paste"sv, right_click_action::paste},
                                  std::pair{L"menu"sv, right_click_action::menu},
                                  std::pair{L"none"sv, right_click_action::none}},
                       config.mouse.right_click);
    source.boolean(L"mouse.middle_click_paste", config.mouse.middle_click_paste);

    constexpr auto policy_values = std::array{std::pair{L"deny"sv, clipboard_policy::deny},
                                               std::pair{L"allow"sv, clipboard_policy::allow}};
    source.enumeration(L"clipboard.read_policy", policy_values, config.clipboard.read_policy);
    source.enumeration(L"clipboard.write_policy", policy_values, config.clipboard.write_policy);
    source.enumeration(L"clipboard.selection_policy", policy_values, config.clipboard.selection_policy);
    source.dword(L"clipboard.paste_max_size", config.clipboard.paste_max_size);
    source.enumeration(L"clipboard.copy_format",
                       std::array{std::pair{L"text"sv, clipboard_format::text},
                                  std::pair{L"html"sv, clipboard_format::html},
                                  std::pair{L"rtf"sv, clipboard_format::rtf}},
                       config.clipboard.copy_format);
    source.boolean(L"clipboard.large_paste_warning", config.clipboard.large_paste_warning);
    source.boolean(L"clipboard.multi_line_paste_confirm", config.clipboard.multi_line_paste_confirm);
    source.boolean(L"clipboard.bracketed_paste_enable", config.clipboard.bracketed_paste);

    source.boolean(L"hyperlink.enable", config.hyperlink.enable);
    source.enumeration(L"hyperlink.underline_style",
                       std::array{std::pair{L"none"sv, text_underline_style::none},
                                  std::pair{L"single"sv, text_underline_style::single},
                                  std::pair{L"double"sv, text_underline_style::double_underline},
                                  std::pair{L"dotted"sv, text_underline_style::dotted},
                                  std::pair{L"dashed"sv, text_underline_style::dashed}},
                       config.hyperlink.underline);
    source.enumeration(L"hyperlink.open_policy",
                       std::array{std::pair{L"allow"sv, hyperlink_open_policy::allow},
                                  std::pair{L"deny"sv, hyperlink_open_policy::deny}},
                       config.hyperlink.open_policy);
    source.boolean(L"hyperlink.ctrl_click", config.hyperlink.ctrl_click);
    source.enumeration(L"hyperlink.modifier",
                       std::array{std::pair{L"none"sv, hyperlink_modifier::none},
                                  std::pair{L"control"sv, hyperlink_modifier::control},
                                  std::pair{L"alt"sv, hyperlink_modifier::alt},
                                  std::pair{L"shift"sv, hyperlink_modifier::shift}},
                       config.hyperlink.modifier);

    source.boolean(L"title.force_corehost", config.title.force_corehost);
    source.boolean(L"window.shadow", config.window_behavior.shadow);
    source.enumeration(L"window.launch_mode",
                       std::array{std::pair{L"automatic"sv, launch_mode::automatic}, std::pair{L"default"sv, launch_mode::automatic},
                                  std::pair{L"maximized"sv, launch_mode::maximized},
                                  std::pair{L"fullscreen"sv, launch_mode::fullscreen}},
                       config.window_behavior.launch);
    registry_detail::read_signed(source, L"window.position_x", config.window_behavior.position_x);
    registry_detail::read_signed(source, L"window.position_y", config.window_behavior.position_y);
    source.boolean(L"window.always_on_top", config.window_behavior.always_on_top);
    source.boolean(L"window.inherit_working_directory", config.window_behavior.inherit_working_directory);
    source.boolean(L"window.allow_move_resize", config.window_behavior.allow_move_resize);

    registry_detail::read_signed(source, L"scrollback.lines", config.scrollback.lines);
    source.boolean(L"scrollback.smooth", config.scrollback.smooth);
    source.boolean(L"scrollback.scroll_on_output", config.scrollback.scroll_on_output);
    source.boolean(L"scrollback.scroll_to_bottom_on_input", config.scrollback.scroll_to_bottom_on_input);
    source.dword(L"scrollback.animation_duration", config.scrollback.animation_duration);
    source.float32(L"scrollback.width", config.scrollback.width);

    source.enumeration(L"bell.mode",
                       std::array{std::pair{L"none"sv, bell_mode_full::none},
                                  std::pair{L"auditory"sv, bell_mode_full::auditory},
                                  std::pair{L"visual"sv, bell_mode_full::visual},
                                  std::pair{L"window"sv, bell_mode_full::window},
                                  std::pair{L"taskbar"sv, bell_mode_full::taskbar}},
                       config.bell.mode);

    source.boolean(L"notification.enable", config.notification.enable);
    source.enumeration(L"notification.policy", policy_values, config.notification.policy);
    source.boolean(L"notification.sound", config.notification.sound);
    source.boolean(L"notification.only_when_unfocused", config.notification.only_when_unfocused);

    source.enumeration(L"progress.display",
                       std::array{std::pair{L"none"sv, progress_display::none},
                                  std::pair{L"tab"sv, progress_display::tab},
                                  std::pair{L"taskbar"sv, progress_display::taskbar}},
                       config.progress.display);
    source.boolean(L"progress.allow_program", config.progress.allow_program);

    source.text(L"term.term_name", config.term.name);
    source.text(L"term.colorterm", config.term.colorterm);
    source.text(L"term.term_program", config.term.program);
    source.text(L"term.term_program_version", config.term.program_version);

    source.boolean(L"graphics.sixel_enable", config.graphics.sixel);
    source.boolean(L"graphics.kitty_enable", config.graphics.kitty);
    source.boolean(L"graphics.iterm2_enable", config.graphics.iterm2);
    source.boolean(L"graphics.unicode_placeholder", config.graphics.unicode_placeholder);
    source.boolean(L"graphics.confirm_large_image", config.graphics.confirm_large_image);
    source.enumeration(L"graphics.file_path_policy",
                       std::array{std::pair{L"deny"sv, graphics_file_policy::deny},
                                  std::pair{L"allow"sv, graphics_file_policy::allow}},
                       config.graphics.file_path_policy);

    source.dword(L"render.frame_rate_limit", config.render.frame_rate_limit);
    source.enumeration(L"render.colorspace",
                       std::array{std::pair{L"srgb"sv, colorspace_mode::srgb},
                                  std::pair{L"bt2020"sv, colorspace_mode::bt2020}},
                       config.render.colorspace);
    source.boolean(L"render.retro_effect", config.render.retro_effect);

    source.boolean(L"ime.tsf_enabled", config.ime.tsf_enabled);
    source.dword(L"ime.candidate_offset_cells", config.ime.candidate_offset_cells);
    source.boolean(L"ime.message_pump", config.ime.message_pump);
    source.boolean(L"accessibility.uia_enable", config.accessibility.uia_enable);
    source.dword(L"accessibility.high_contrast", config.accessibility.high_contrast);
    source.boolean(L"accessibility.reduce_motion", config.accessibility.reduce_motion);

    registry_detail::sync_legacy(config);

    source.boolean(L"window.dark_mode", config.window.dark_mode);
    source.dword(L"window.min_columns", config.window.min_columns);
    source.dword(L"window.min_rows", config.window.min_rows);
    source.enumeration(L"window.copy_line_ending",
                       std::array{std::pair{L"crlf"sv, copy_line_ending::crlf},
                                  std::pair{L"lf"sv, copy_line_ending::lf}},
                       config.window.copy_ending);

    source.enumeration(L"window.blur",
                       std::array{std::pair{L"none"sv, backdrop_mode::none},
                                  std::pair{L"mica"sv, backdrop_mode::mica},
                                  std::pair{L"acrylic"sv, backdrop_mode::acrylic}},
                       config.window.backdrop);
    source.enumeration(L"window.backdrop",
                       std::array{std::pair{L"none"sv, backdrop_mode::none},
                                  std::pair{L"mica"sv, backdrop_mode::mica},
                                  std::pair{L"acrylic"sv, backdrop_mode::acrylic}},
                       config.window.backdrop);
    std::uint32_t opacity = 0;
    if (source.dword(L"window.opacity", opacity) && opacity <= 255)
    {
        config.window.opacity = static_cast<std::uint8_t>(opacity);
    }
    source.enumeration(L"window.scrollbar",
                       std::array{std::pair{L"auto_hide"sv, scrollbar_visibility::auto_hide},
                                  std::pair{L"always"sv, scrollbar_visibility::always}},
                       config.window.scrollbar);
    source.float32(L"window.font_size_dip", config.window.font_size_dip);
    source.enumeration(L"window.cursor_shape",
                       std::array{std::pair{L"automatic"sv, cursor_style::automatic},
                                  std::pair{L"beam"sv, cursor_style::beam},
                                  std::pair{L"block"sv, cursor_style::block},
                                  std::pair{L"underline"sv, cursor_style::underline},
                                  std::pair{L"double_underline"sv, cursor_style::double_underline},
                                  std::pair{L"hollow_block"sv, cursor_style::hollow_block},
                                  std::pair{L"vintage"sv, cursor_style::vintage}},
                       config.window.cursor_shape);
    registry_detail::read_signed(source, L"window.scrollback_lines", config.window.scrollback_lines);
    source.dword(L"window.mouse_wheel_lines", config.window.mouse_wheel_lines);
    source.enumeration(L"window.right_click",
                       std::array{std::pair{L"automatic"sv, right_click_action::automatic},
                                  std::pair{L"copy"sv, right_click_action::copy},
                                  std::pair{L"paste"sv, right_click_action::paste},
                                  std::pair{L"menu"sv, right_click_action::menu},
                                  std::pair{L"none"sv, right_click_action::none}},
                       config.window.right_click);
    source.boolean(L"window.uia_enabled", config.window.uia_enabled);
    source.boolean(L"window.tsf_enabled", config.window.tsf_enabled);
    source.dword(L"window.cursor_blink_ms", config.window.cursor_blink_ms);
    source.dword(L"window.selection_auto_scroll_interval_ms", config.window.selection_auto_scroll_interval_ms);
    source.dword(L"window.selection_auto_scroll_edge_rows", config.window.selection_auto_scroll_edge_rows);
    source.enumeration(L"window.exit_policy",
                       std::array{std::pair{L"keep_open"sv, client_exit_policy::keep_open},
                                  std::pair{L"exit_if_never_read_input"sv,
                                            client_exit_policy::exit_if_never_read_input},
                                  std::pair{L"always_exit"sv, client_exit_policy::always_exit}},
                       config.window.exit_policy);
    source.dword(L"window.initial_columns", config.window.initial_columns);
    source.dword(L"window.initial_rows", config.window.initial_rows);
    source.dword(L"window.candidate_offset_cells", config.window.candidate_offset_cells);
    source.enumeration(L"window.hyperlink",
                       std::array{std::pair{L"none"sv, hyperlink_modifier::none},
                                  std::pair{L"control"sv, hyperlink_modifier::control},
                                  std::pair{L"alt"sv, hyperlink_modifier::alt},
                                  std::pair{L"shift"sv, hyperlink_modifier::shift}},
                       config.window.hyperlink);
    source.enumeration(L"window.bell",
                       std::array{std::pair{L"off"sv, bell_mode::off},
                                  std::pair{L"visual"sv, bell_mode::visual}},
                       config.window.bell);
    source.enumeration(L"window.text_options.font",
                       std::array{std::pair{L"cascadia_mono"sv, uitext::font_family::cascadia_mono},
                                  std::pair{L"cascadia_code"sv, uitext::font_family::cascadia_code}},
                       config.window.text_options.font);
    source.boolean(L"window.text_options.contrast", config.window.text_options.contrast);
    source.boolean(L"window.text_options.alpha_correction", config.window.text_options.alpha_correction);

    registry_detail::sync_palette(config);
    return config;
}
} // namespace corehost::window
