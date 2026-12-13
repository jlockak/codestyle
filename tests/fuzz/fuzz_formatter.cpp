#include "FuzzHarness.h"

#include "../src/config/Config.h"
#include "cstyle/Formatter.h"

#include <cstdlib>
#include <iostream>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    if (size < 2)
    {
        return 0;
    }
    const std::uint8_t mode = data[0];
    const auto language = (mode & 1U) == 0 ? cstyle::Language::cpp : cstyle::Language::c;
    const auto styles = cstyle::config::styles();
    const auto settings = cstyle::config::preset(styles[(mode >> 1U) % styles.size()]).value_or(cstyle::Settings{});
    const bool explain = (mode & 0x80U) != 0;
    const std::string_view source(reinterpret_cast<const char*>(data + 1), size - 1);
    const auto first = cstyle::format(source, language, settings, {}, {}, explain);
    if (!first.safe())
    {
        if (first.bytes != source)
        {
            std::cerr << "unsafe refusal mutated source bytes\n";
            std::abort();
        }
        return 0;
    }
    const auto second = cstyle::format(first.bytes, language, settings, {}, {}, explain);
    if (!second.safe() || second.bytes != first.bytes)
    {
        std::cerr << "formatted output failed 2nd-pass stability\n";
        std::abort();
    }
    return 0;
}
