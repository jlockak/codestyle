#pragma once

#include "cstyle/Formatter.h"

#include <cstddef>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::cli
{
namespace fs = std::filesystem;
enum class Mode
{
    print, check, diff, write, generate
};

struct Options
{
    std::vector<fs::path> paths;
    std::optional<fs::path> config;
    std::optional<fs::path> stdin_filename;
    std::optional<Language> language;
    std::optional<cstyle::Settings> style;
    std::optional<std::string> style_name;
    std::vector<cstyle::LineRange> line_ranges;
    std::vector<cstyle::ByteRange> byte_ranges;
    Mode mode = Mode::print;
    bool stdin_input = false;
    bool changed = false;
    bool staged = false;
    bool strict = false;
    bool recursive = false;
    bool no_ignore = false;
    bool verbose = false;
    bool stats = false;
    bool report_json = false;
    bool explain = false;
    std::size_t jobs = 1;
    bool help = false;
    bool version = false;
    bool list_styles = false;
};
std::string_view usage_text();
std::vector<std::string> command_args(int argc, char** argv);
Options parse_options(const std::vector<std::string>& args);
}
