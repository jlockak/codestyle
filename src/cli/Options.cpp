#include "cli/Options.h"

#include "config/Config.h"
#include "cli/discovery/Files.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <set>
#include <stdexcept>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <shellapi.h>
#endif

namespace cstyle::cli
{
namespace
{
using namespace std::literals;
constexpr std::string_view usage = R"(Usage: cstyle [--check|--diff|--in-place] [--strict] [--config PATH|--style NAME]
              [--language c|cpp] [--recursive] [--no-ignore] [--jobs N]
              [--lines START[:END]]... [--offset N [--length M]]
              [--verbose] [--stats] [--explain] [--report=json] FILE...
       cstyle --changed [--check|--diff|--in-place] [--strict] [--config PATH|--style NAME]
              [--language c|cpp] [--no-ignore] [--jobs N] [--verbose] [--stats] [--explain]
              [--report=json]
       cstyle --staged [--check|--diff] [--strict] [--config PATH|--style NAME]
              [--language c|cpp] [--no-ignore] [--jobs N] [--verbose] [--stats] [--explain]
              [--report=json]
       cstyle --stdin [--stdin-filename PATH] [--language c|cpp] [--config PATH|--style NAME]
              [--strict] [--no-ignore] [--jobs N] [--check|--diff] [--lines START[:END]]...
              [--offset N [--length M]] [--verbose] [--stats] [--explain] [--report=json]
       cstyle [--style NAME|--config PATH] --generate-config
       cstyle --list-styles | --version | --help
)";
struct ModeFlag
{
    std::string_view name;
    Mode mode;
};

struct BoolFlag
{
    std::string_view name;
    bool Options::* field;
};
constexpr std::array mode_flags = {
    ModeFlag{"--check"sv, Mode::check},
    ModeFlag{"--diff"sv, Mode::diff},
    ModeFlag{"--in-place"sv, Mode::write},
    ModeFlag{"--generate-config"sv, Mode::generate},
};
constexpr std::array bool_flags = {
    BoolFlag{"--strict"sv, &Options::strict},
    BoolFlag{"--recursive"sv, &Options::recursive},
    BoolFlag{"--no-ignore"sv, &Options::no_ignore},
    BoolFlag{"--changed"sv, &Options::changed},
    BoolFlag{"--staged"sv, &Options::staged},
    BoolFlag{"--verbose"sv, &Options::verbose},
    BoolFlag{"--stats"sv, &Options::stats},
    BoolFlag{"--explain"sv, &Options::explain},
    BoolFlag{"--stdin"sv, &Options::stdin_input},
    BoolFlag{"--help"sv, &Options::help},
    BoolFlag{"--version"sv, &Options::version},
    BoolFlag{"--list-styles"sv, &Options::list_styles},
};
constexpr std::array valued_flags = {
    "--config"sv,
    "--stdin-filename"sv,
    "--language"sv,
    "--style"sv,
    "--lines"sv,
    "--offset"sv,
    "--length"sv,
    "--jobs"sv,
};
std::size_t parse_size(std::string_view value, std::string_view flag)
{
    if (value.empty())
    {
        throw std::runtime_error("invalid value for " + std::string(flag));
    }
    std::size_t number = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
    {
        throw std::runtime_error("invalid value for " + std::string(flag));
    }
    return number;
}

cstyle::LineRange parse_line_range(std::string_view value)
{
    const auto colon = value.find(':');
    if (colon == value.npos)
    {
        const auto line = parse_size(value, "--lines");
        if (line == 0)
        {
            throw std::runtime_error("--lines requires 1-based line numbers");
        }
        return {line, line};
    }
    if (value.find(':', colon + 1) != value.npos)
    {
        throw std::runtime_error("invalid value for --lines");
    }
    const auto start = parse_size(value.substr(0, colon), "--lines");
    const auto end = parse_size(value.substr(colon + 1), "--lines");
    if (start == 0 || end < start)
    {
        throw std::runtime_error("invalid line range");
    }
    return {start, end};
}

bool apply_simple_flag(std::string_view option, Options& result)
{
    for (const auto& entry : mode_flags)
    {
        if (option == entry.name)
        {
            if (result.mode != Mode::print)
            {
                throw std::runtime_error("conflicting modes");
            }
            result.mode = entry.mode;
            return true;
        }
    }
    for (const auto& entry : bool_flags)
    {
        if (option == entry.name)
        {
            result.*(entry.field) = true;
            return true;
        }
    }
    if (option == "--report")
    {
        throw std::runtime_error("use --report=json");
    }
    if (option.starts_with("--report="))
    {
        const auto fmt = option.substr(9);
        if (fmt != "json")
        {
            throw std::runtime_error("unsupported report format " + std::string(fmt));
        }
        result.report_json = true;
        return true;
    }
    return false;
}

Language parse_language(std::string_view value)
{
    if (value == "c")
    {
        return Language::c;
    }
    if (value == "cpp")
    {
        return Language::cpp;
    }
    throw std::runtime_error("expected language c or cpp");
}

void apply_range_or_job_flag(
    std::string_view option,
    std::string_view value,
    Options& result,
    std::optional<std::size_t>& offset,
    std::optional<std::size_t>& length
)
{
    if (option == "--lines")
    {
        result.line_ranges.push_back(parse_line_range(value));
    }
    else if (option == "--offset")
    {
        offset = parse_size(value, "--offset");
    }
    else if (option == "--length")
    {
        length = parse_size(value, "--length");
    }
    else if (option == "--jobs")
    {
        result.jobs = parse_size(value, "--jobs");
        if (result.jobs == 0)
        {
            throw std::runtime_error("invalid value for --jobs");
        }
    }
    else
    {
        result.language = parse_language(value);
    }
}

void apply_valued_flag(
    std::string_view option,
    std::string_view value,
    Options& result,
    std::optional<std::size_t>& offset,
    std::optional<std::size_t>& length
)
{
    if (option == "--config")
    {
        result.config = path_from_utf8(value);
    }
    else if (option == "--stdin-filename")
    {
        if (value.empty())
        {
            throw std::runtime_error("invalid value for --stdin-filename");
        }
        result.stdin_filename = path_from_utf8(value);
    }
    else if (option == "--style")
    {
        result.style = cstyle::config::preset(value);
        if (!result.style)
        {
            throw std::runtime_error("unknown style " + std::string(value));
        }
        result.style_name = std::string(value);
    }
    else
    {
        apply_range_or_job_flag(option, value, result, offset, length);
    }
}

bool has_generate_selectors(const Options& result)
{
    return !result.paths.empty() || result.stdin_input || result.changed || result.staged;
}

void validate_generate_mode(const Options& result, bool has_ranges, std::size_t seen_count, int arg_count)
{
    const std::size_t expected_seen = (result.style || result.config) ? 2U : 1U;
    const int expected_args = (result.style || result.config) ? 4 : 2;
    if (seen_count != expected_seen || arg_count != expected_args || has_generate_selectors(result) || has_ranges)
    {
        throw std::runtime_error("--generate-config accepts only --style or --config");
    }
}

void validate_git_selection(const Options& result, bool has_ranges)
{
    if (!result.paths.empty() || result.recursive || result.stdin_input || has_ranges)
    {
        throw std::runtime_error("--changed and --staged cannot be combined with files, recursion, stdin, or ranges");
    }
    if (result.mode == Mode::print)
    {
        throw std::runtime_error("--changed and --staged require an explicit mode");
    }
    if (result.staged && result.mode == Mode::write)
    {
        throw std::runtime_error("--staged supports only --check or --diff");
    }
}

void validate_stdin_or_path_selection(const Options& result)
{
    if (result.stdin_input)
    {
        if (!result.paths.empty() || result.recursive || result.mode == Mode::write)
        {
            throw std::runtime_error("stdin conflicts with files, recursion, or writing");
        }
        return;
    }
    if (result.paths.empty() || (result.mode == Mode::print && (result.paths.size() != 1 || result.recursive)))
    {
        throw std::runtime_error("multiple files and recursion require an explicit mode");
    }
}

void validate_selection(const Options& result, bool has_ranges, std::size_t seen_count, int arg_count)
{
    if (result.mode == Mode::generate)
    {
        validate_generate_mode(result, has_ranges, seen_count, arg_count);
        return;
    }
    if (result.help || result.version || result.list_styles)
    {
        if (arg_count != 2)
        {
            throw std::runtime_error("this option must be used alone");
        }
        return;
    }
    if (result.changed || result.staged)
    {
        validate_git_selection(result, has_ranges);
        return;
    }
    validate_stdin_or_path_selection(result);
}

void validate_flag_conflicts(const Options& result)
{
    if (result.style && (result.config || result.strict))
    {
        throw std::runtime_error("--style conflicts with --config and --strict");
    }
    if (result.changed && result.staged)
    {
        throw std::runtime_error("--changed and --staged cannot be used together");
    }
    if (result.stdin_filename && !result.stdin_input)
    {
        throw std::runtime_error("--stdin-filename requires --stdin");
    }
    if (result.report_json && result.mode != Mode::check)
    {
        throw std::runtime_error("--report=json requires --check");
    }
}

void validate_options(const Options& result, bool has_ranges, std::size_t seen_count, int arg_count)
{
    validate_flag_conflicts(result);
    validate_selection(result, has_ranges, seen_count, arg_count);
    if (has_ranges && (result.recursive || result.paths.size() > 1))
    {
        throw std::runtime_error("range formatting requires a single file or stdin");
    }
}

void process_option_token(
    int& i,
    const std::vector<std::string>& args,
    Options& result,
    std::optional<std::size_t>& offset,
    std::optional<std::size_t>& length,
    std::set<std::string_view>& seen
)
{
    const std::string_view option = args[i];
    if (option != "--lines" && !seen.insert(option).second)
    {
        throw std::runtime_error("duplicate option");
    }
    if (apply_simple_flag(option, result))
    {
        return;
    }
    if (std::find(valued_flags.begin(), valued_flags.end(), option) == valued_flags.end())
    {
        throw std::runtime_error("unknown option " + std::string(option));
    }
    if (++i == static_cast<int>(args.size()) || std::string_view(args[i]).starts_with("--"))
    {
        throw std::runtime_error("missing option value");
    }
    apply_valued_flag(option, args[i], result, offset, length);
}
}
std::string_view usage_text()
{
    return usage;
}

std::vector<std::string> command_args(int argc, char** argv)
{
    std::vector<std::string> args;
#ifdef _WIN32
    int wargc = 0;
    if (LPWSTR * wargv = CommandLineToArgvW(GetCommandLineW(), &wargc))
    {
        args.reserve(static_cast<std::size_t>(wargc));
        for (int i = 0; i < wargc; ++i)
        {
            const int needed = WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, nullptr, 0, nullptr, nullptr);
            std::string utf8(needed > 0 ? static_cast<std::size_t>(needed - 1) : 0, '\0');
            if (needed > 1)
            {
                WideCharToMultiByte(CP_UTF8, 0, wargv[i], -1, utf8.data(), needed, nullptr, nullptr);
            }
            args.push_back(std::move(utf8));
        }
        LocalFree(wargv);
        return args;
    }
#endif
    args.reserve(static_cast<std::size_t>(argc));
    for (int i = 0; i < argc; ++i)
    {
        args.emplace_back(argv[i]);
    }
    return args;
}

bool consume_non_flag_token(std::string_view option, bool& flags, Options& result)
{
    if (flags && option == "--")
    {
        flags = false;
        return true;
    }
    if (flags && option == "-")
    {
        result.stdin_input = true;
        return true;
    }
    if (!flags || option.size() <= 1 || !option.starts_with('-'))
    {
        result.paths.push_back(path_from_utf8(option));
        return true;
    }
    return false;
}

Options parse_options(const std::vector<std::string>& args)
{
    Options result;
    const auto count = static_cast<int>(args.size());
    std::optional<std::size_t> offset;
    std::optional<std::size_t> length;
    std::set<std::string_view> seen;
    bool flags = true;
    for (int i = 1; i < count; ++i)
    {
        if (!consume_non_flag_token(args[i], flags, result))
        {
            process_option_token(i, args, result, offset, length, seen);
        }
    }
    if (length && !offset)
    {
        throw std::runtime_error("--length requires --offset");
    }
    if (offset)
    {
        result.byte_ranges.push_back({*offset, length.value_or(0)});
    }
    const bool has_ranges = !result.line_ranges.empty() || !result.byte_ranges.empty();
    validate_options(result, has_ranges, seen.size(), count);
    return result;
}
}
