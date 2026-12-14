#pragma once

#include <algorithm>
#include <cstddef>
#include <string_view>
#include <vector>

namespace cstyle::detail
{
inline std::size_t columns(std::string_view bytes, unsigned tab_width)
{
    std::size_t column = 0;
    for (const auto c : bytes)
    {
        if (c == '\t')
        {
            column += tab_width - column % tab_width;
        }
        else
        {
            ++column;
        }
    }
    return column;
}

inline std::vector<std::size_t> line_starts(std::string_view bytes)
{
    std::vector<std::size_t> starts{0};
    for (std::size_t i = 0; i < bytes.size(); ++i)
    {
        if (bytes[i] != '\r' && bytes[i] != '\n')
        {
            continue;
        }
        if (bytes[i] == '\r' && i + 1 < bytes.size() && bytes[i + 1] == '\n')
        {
            ++i;
        }
        starts.push_back(i + 1);
    }
    return starts;
}

inline std::size_t line_at(const std::vector<std::size_t>& starts, std::size_t offset)
{
    return static_cast<std::size_t>(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin() - 1);
}

inline bool is_horiz(char c)
{
    return c == ' ' || c == '\t';
}

inline bool is_space_or_eol(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}
}
