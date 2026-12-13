#include "FuzzHarness.h"

#include "../src/core/Lexer.h"

#include <cstdlib>
#include <iostream>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const std::string_view input(size == 0 ? "" : reinterpret_cast<const char*>(data), size);
    for (const auto lang :{cstyle::Language::c, cstyle::Language::cpp})
    {
        const auto tokens = cstyle::detail::lex(input, lang);
        std::size_t cursor = 0;
        for (const auto& token : tokens)
        {
            if (token.begin != cursor || token.end < token.begin || token.end > input.size())
            {
                std::cerr << "non-contiguous token invariant broken\n";
                std::abort();
            }
            cursor = token.end;
        }
        if (cursor != input.size())
        {
            std::cerr << "incomplete token coverage invariant broken\n";
            std::abort();
        }
    }
    return 0;
}
