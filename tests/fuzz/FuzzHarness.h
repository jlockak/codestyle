#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <vector>

extern "C" int LLVMFuzzerTestOneInput(const std::uint8_t* data, std::size_t size);

#ifndef CSTYLE_USE_LIBFUZZER

namespace cstyle::fuzz
{
inline int run_path(const std::filesystem::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        std::cerr << "cannot read seed: " << path.string() << '\n';
        return 1;
    }
    std::ostringstream buffer;
    buffer << input.rdbuf();
    const std::string bytes = buffer.str();
    const auto* ptr = bytes.empty() ? nullptr : reinterpret_cast<const std::uint8_t*>(bytes.data());
    LLVMFuzzerTestOneInput(ptr, bytes.size());
    return 0;
}
}
int main(int argc, char** argv)
{
    namespace fs = std::filesystem;
    if (argc < 2)
    {
        std::cerr << "usage: fuzz_runner PATH...\n";
        return 2;
    }
    for (int i = 1; i < argc; ++i)
    {
        const fs::path target(argv[i]);
        std::error_code ec;
        if (fs::is_directory(target, ec))
        {
            std::vector<fs::path> entries;
            for (const auto& entry : fs::recursive_directory_iterator(target, ec))
            {
                if (entry.is_regular_file(ec))
                {
                    entries.push_back(entry.path());
                }
            }
            for (const auto& file : entries)
            {
                if (cstyle::fuzz::run_path(file) != 0)
                {
                    return 1;
                }
            }
        }
        else if (cstyle::fuzz::run_path(target) != 0)
        {
            return 1;
        }
    }
    return 0;
}

#endif
