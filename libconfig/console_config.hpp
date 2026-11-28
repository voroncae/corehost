#pragma once

#include "text_measurement.hpp"

#include <cstddef>
#include <cstdint>

namespace corehost::window
{
    inline constexpr std::uint32_t default_start_acp = 65001;
    inline constexpr std::uint32_t default_initial_columns = 120;
    inline constexpr std::uint32_t default_initial_rows = 30;
    inline constexpr std::uint32_t default_min_columns = 36;
    inline constexpr std::uint32_t default_min_rows = 2;
    inline constexpr bool default_ambiguous_is_wide = false;

    struct console_config final
    {
        screen::text_measurement text_measurement{screen::default_text_measurement};
        std::uint32_t start_acp{default_start_acp};
        std::uint32_t initial_cols{default_initial_columns};
        std::uint32_t initial_rows{default_initial_rows};
        std::uint32_t min_columns{default_min_columns};
        std::uint32_t min_rows{default_min_rows};
        bool ambiguous_is_wide{default_ambiguous_is_wide};
    };
}