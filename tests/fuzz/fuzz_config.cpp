#include "FuzzHarness.h"

#include "../src/config/Config.h"

#include <cstdlib>
#include <iostream>
#include <string>
#include <string_view>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size)
{
    const std::string_view input(size == 0 ? "" : reinterpret_cast<const char*>(data), size);
    cstyle::Settings first;
    std::string error;
    if (cstyle::config::parse(input, first, error))
    {
        const std::string emitted = cstyle::config::generate(first);
        cstyle::Settings reparsed;
        std::string re_error;
        if (!cstyle::config::parse(emitted, reparsed, re_error))
        {
            std::cerr << "generated config failed reparse: " << re_error << '\n';
            std::abort();
        }
        if (cstyle::config::generate(reparsed) != emitted)
        {
            std::cerr << "generated config round-trip drift\n";
            std::abort();
        }
    }
    return 0;
}
