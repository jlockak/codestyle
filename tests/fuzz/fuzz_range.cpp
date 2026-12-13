#include "FuzzHarness.h"

#include "../src/config/Config.h"
#include "cstyle/Formatter.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <string_view>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    if (size < 4)
    {
        return 0;
    }
    const std::uint8_t mode = data[0];
    const std::uint8_t a = data[1];
    const std::uint8_t b = data[2];
    const auto language = (mode & 1U) == 0 ? cstyle::Language::cpp : cstyle::Language::c;
    const auto styles = cstyle::config::styles();
    const auto settings = cstyle::config::preset(styles[(mode >> 1U) % styles.size()]).value_or(cstyle::Settings{});
    const std::string_view source(reinterpret_cast<const char*>(data + 3), size - 3);
    std::vector<cstyle::LineRange> line_ranges;
    std::vector<cstyle::ByteRange> byte_ranges;
    if ((mode & 0x40U) == 0)
    {
        const std::size_t start = static_cast<std::size_t>(a % 16U) + 1;
        const std::size_t end = start + static_cast<std::size_t>(b % 8U);
        line_ranges.push_back({start, end});
    }
    else if (!source.empty())
    {
        const std::size_t off = static_cast<std::size_t>(a) % source.size();
        const std::size_t len = static_cast<std::size_t>(b) % (source.size() - off + 1);
        byte_ranges.push_back({off, len});
    }
    const auto first = cstyle::format(source, language, settings, line_ranges, byte_ranges, false);
    const auto explained = cstyle::format(source, language, settings, line_ranges, byte_ranges, true);
    if (first.bytes != explained.bytes || first.safe() != explained.safe())
    {
        std::cerr << "explain altered formatting output\n";
        std::abort();
    }
    if (!first.safe())
    {
        if (first.bytes != source)
        {
            std::cerr << "range refusal mutated source bytes\n";
            std::abort();
        }
        return 0;
    }
    return 0;
}
