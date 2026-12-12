#include "../config/Config.h"
#include "Files.h"

#include <algorithm>
#include <charconv>
#include <iostream>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
namespace fs = std::filesystem;
using cstyle::Language;
enum class Mode
{
    print, check, diff, write, generate
};

struct Options
{
    std::vector<fs::path> paths;
    std::optional<fs::path> config;
    std::optional<Language> language;
    std::optional<cstyle::Settings> style;
    std::vector<cstyle::LineRange> line_ranges;
    std::vector<cstyle::ByteRange> byte_ranges;
    Mode mode = Mode::print;
    bool stdin_input = false;
    bool strict = false;
    bool recursive = false;
    bool help = false;
    bool version = false;
    bool list_styles = false;
};
constexpr std::string_view usage = R"(Usage: cstyle [--check|--diff|--in-place] [--strict] [--config PATH|--style NAME]
              [--language c|cpp] [--recursive] [--lines START[:END]]...
              [--offset N [--length M]] FILE...
       cstyle --stdin [--language c|cpp] [--config PATH|--style NAME] [--strict] [--check|--diff]
              [--lines START[:END]]... [--offset N [--length M]]
       cstyle [--style NAME|--config PATH] --generate-config
       cstyle --list-styles | --version | --help
)";
std::size_t parse_size(std::string_view value, std::string_view flag)
{
    if (value.empty())
        throw std::runtime_error("invalid value for " + std::string(flag));
    std::size_t number = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end)
        throw std::runtime_error("invalid value for " + std::string(flag));
    return number;
}

cstyle::LineRange parse_line_range(std::string_view value)
{
    const auto colon = value.find(':');
    if (colon == value.npos)
    {
        const auto line = parse_size(value, "--lines");
        if (line == 0)
            throw std::runtime_error("--lines requires 1-based line numbers");
        return {line, line};
    }
    if (value.find(':', colon + 1) != value.npos)
        throw std::runtime_error("invalid value for --lines");
    const auto start = parse_size(value.substr(0, colon), "--lines");
    const auto end = parse_size(value.substr(colon + 1), "--lines");
    if (start == 0 || end < start)
        throw std::runtime_error("invalid line range");
    return {start, end};
}

Options arguments(int count, char** args)
{
    Options result;
    std::optional<std::size_t> offset;
    std::optional<std::size_t> length;
    const auto set_mode = [&](Mode mode) {
        if (result.mode != Mode::print)
            throw std::runtime_error("conflicting modes");
        result.mode = mode;
    };
    std::set<std::string_view> seen;
    bool flags = true;
    for (int i = 1; i < count; ++i)
    {
        const std::string_view option = args[i];
        if (flags && option == "--")
        {
            flags = false;
            continue;
        }
        if (flags && option.size() > 1 && option.starts_with('-'))
        {
            if (option != "--lines" && !seen.insert(option).second)
                throw std::runtime_error("duplicate option");
            if (option == "--check")
                set_mode(Mode::check);
            else if (option == "--diff")
                set_mode(Mode::diff);
            else if (option == "--in-place")
                set_mode(Mode::write);
            else if (option == "--generate-config")
                set_mode(Mode::generate);
            else if (option == "--strict")
                result.strict = true;
            else if (option == "--recursive")
                result.recursive = true;
            else if (option == "--stdin")
                result.stdin_input = true;
            else if (option == "--help")
                result.help = true;
            else if (option == "--version")
                result.version = true;
            else if (option == "--list-styles")
                result.list_styles = true;
            else if (option == "--config" || option == "--language" || option == "--style" || option == "--lines"
                || option == "--offset" || option == "--length")
            {
                if (++i == count || std::string_view(args[i]).starts_with("--"))
                    throw std::runtime_error("missing option value");
                const std::string_view value = args[i];
                if (option == "--config")
                    result.config = args[i];
                else if (option == "--style")
                {
                    result.style = cstyle::config::preset(value);
                    if (!result.style)
                        throw std::runtime_error("unknown style " + std::string(value));
                }
                else if (option == "--lines")
                    result.line_ranges.push_back(parse_line_range(value));
                else if (option == "--offset")
                    offset = parse_size(value, "--offset");
                else if (option == "--length")
                    length = parse_size(value, "--length");
                else if (value == "c")
                    result.language = Language::c;
                else if (value == "cpp")
                    result.language = Language::cpp;
                else
                    throw std::runtime_error("expected language c or cpp");
            }
            else
                throw std::runtime_error("unknown option " + std::string(option));
        }
        else if (flags && option == "-")
            result.stdin_input = true;
        else
            result.paths.emplace_back(args[i]);
    }
    if (length && !offset)
        throw std::runtime_error("--length requires --offset");
    if (offset)
        result.byte_ranges.push_back({*offset, length.value_or(0)});
    const bool has_ranges = !result.line_ranges.empty() || !result.byte_ranges.empty();
    if (result.style && (result.config || result.strict))
        throw std::runtime_error("--style conflicts with --config and --strict");
    if (result.mode == Mode::generate)
    {
        const auto source = result.style || result.config;
        if (seen.size() != (source ? 2 : 1) || !result.paths.empty() || result.stdin_input || has_ranges || count
            != (source ? 4 : 2))
            throw std::runtime_error("--generate-config accepts only --style or --config");
    }
    else if (result.help || result.version || result.list_styles)
    {
        if (count != 2)
            throw std::runtime_error("this option must be used alone");
    }
    else if (result.stdin_input)
    {
        if (!result.paths.empty() || result.recursive || result.mode == Mode::write)
            throw std::runtime_error("stdin conflicts with files, recursion, or writing");
    }
    else if (result.paths.empty() || (result.mode == Mode::print && (result.paths.size() != 1 || result.recursive)))
        throw std::runtime_error("multiple files and recursion require an explicit mode");
    if (has_ranges && (result.recursive || result.paths.size() > 1))
        throw std::runtime_error("range formatting requires a single file or stdin");
    return result;
}

std::optional<Language> detect(const fs::path& path)
{
    auto suffix = path.extension().string();
    if (suffix == ".c")
        return Language::c;
    for (auto& c : suffix)
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
    if (suffix == ".c" || suffix == ".cc" || suffix == ".cpp" || suffix == ".cxx" || suffix == ".c++" || suffix == ".h"
        || suffix == ".hh" || suffix == ".hpp" || suffix == ".hxx" || suffix == ".h++" || suffix == ".ipp" || suffix
        == ".ixx")
        return Language::cpp;
    return {};
}
struct Input
{
    fs::path path;
    Language language;
    cstyle::Settings settings;
};
std::vector<Input> discover(const Options& options, bool& failed)
{
    if (options.stdin_input)
        return {{{}, options.language.value_or(Language::cpp), {}}};
    std::map<fs::path, Input> unique;
    const auto add = [&](const fs::path& path, bool explicit_path) {
        const auto detected = detect(path);
        if (!detected && !explicit_path)
            return;
        const auto language = options.language ? options.language : detected;
        if (!language)
            throw std::runtime_error("unknown extension, supply --language");
        unique.try_emplace(fs::absolute(path).lexically_normal(), Input{path, *language, {}});
    };
    for (const auto& path : options.paths)
    {
        try
        {
            if (cstyle::cli::symlink_in_path(path))
                throw std::runtime_error("symbolic links are skipped");
            if (fs::is_regular_file(path))
                add(path, true);
            else if (fs::is_directory(path))
            {
                if (!options.recursive)
                    throw std::runtime_error("directory requires --recursive");
                for (const auto& entry : fs::recursive_directory_iterator(path))
                    if (!entry.is_symlink() && entry.is_regular_file())
                        add(entry.path(), false);
            }
            else
                throw std::runtime_error("expected an existing regular file or directory");
        }
        catch (const std::exception& error)
        {
            std::cerr << path << ": " << error.what() << '\n';
            failed = true;
        }
    }
    std::vector<Input> result;
    for (auto& [key, input] : unique)
        result.push_back(std::move(input));
    if (result.empty() && !failed)
    {
        std::cerr << "No C or C++ input files found\n";
        failed = true;
    }
    return result;
}

std::optional<fs::path> lookup(fs::path dir)
{
    for (;;)
    {
        auto candidate = dir / ".cstyle";
        if (fs::exists(fs::symlink_status(candidate)))
            return candidate;
        if (!dir.has_relative_path())
            return {};
        dir = dir.parent_path();
    }
}

cstyle::Settings load_config(const fs::path& path)
{
    try
    {
        if (!fs::is_regular_file(path))
            throw std::runtime_error("expected a configuration file");
        cstyle::Settings settings;
        std::string error;
        if (!cstyle::config::parse(cstyle::cli::read(path), settings, error))
            throw std::runtime_error(error);
        return settings;
    }
    catch (const std::exception& error)
    {
        throw std::runtime_error(path.string() + ": " + error.what());
    }
}

bool apply_config(const Options& options, std::vector<Input>& inputs)
{
    try
    {
        if (options.style)
        {
            for (auto& input : inputs)
                input.settings = *options.style;
            return true;
        }
        if (options.config)
        {
            const auto settings = load_config(*options.config);
            for (auto& input : inputs)
                input.settings = settings;
            return true;
        }
        std::map<fs::path, cstyle::Settings> cache;
        bool valid = true;
        for (auto& input : inputs)
        {
            try
            {
                const auto dir = input.path.empty() ? fs::current_path() : fs::absolute(input.path).parent_path();
                const auto config = lookup(dir.lexically_normal());
                if (!config)
                {
                    if (options.strict)
                        throw std::runtime_error("strict mode requires a .cstyle file");
                    continue;
                }
                auto existing = cache.find(*config);
                if (existing == cache.end())
                    existing = cache.emplace(*config, load_config(*config)).first;
                input.settings = existing->second;
            }
            catch (const std::exception& error)
            {
                std::cerr << (input.path.empty() ? "<stdin>" : input.path.string()) << ": " << error.what() << '\n';
                valid = false;
            }
        }
        return valid;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return false;
    }
}

int process(const Input& input, const Options& options)
{
    const auto mode = options.mode;
    const auto stdin_input = input.path.empty();
    const auto label = stdin_input ? "<stdin>" : input.path.generic_string();
    try
    {
        if (!stdin_input && (cstyle::cli::symlink_in_path(input.path) || !fs::is_regular_file(input.path)))
            throw std::runtime_error("input is no longer a regular file");
        const auto timestamp = mode == Mode::write ? fs::last_write_time(input.path) : fs::file_time_type{};
        const auto original = stdin_input ? cstyle::cli::read(std::cin) : cstyle::cli::read(input.path);
        const auto result = cstyle::format(
            original,
            input.language,
            input.settings,
            options.line_ranges,
            options.byte_ranges
        );
        for (const auto& entry : result.diagnostics)
            std::cerr << label << ':' << entry.line << ':' << entry.column << ": " << entry.message << '\n';
        if (mode == Mode::print)
        {
            std::cout << result.bytes << std::flush;
            if (!std::cout)
                throw std::runtime_error("cannot write stdout");
        }
        if (!result.safe())
            return 3;
        if (result.bytes == original)
            return 0;
        if (mode == Mode::check)
            std::cerr << label << ": formatting differs\n";
        if (mode == Mode::diff)
        {
            cstyle::cli::diff(std::cout, label, original, result.bytes);
            std::cout.flush();
        }
        if (mode == Mode::write)
            cstyle::cli::replace(input.path, original, result.bytes, timestamp);
        if (!std::cout)
            throw std::runtime_error("cannot write stdout");
        return mode == Mode::check || mode == Mode::diff ? 1 : 0;
    }
    catch (const std::exception& error)
    {
        std::cerr << label << ": " << error.what() << '\n';
        return 3;
    }
}
}
int main(int argc, char** argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    Options options;
    try
    {
        options = arguments(argc, argv);
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n' << usage;
        return 2;
    }
    if (options.help || options.version || options.list_styles || options.mode == Mode::generate)
    {
        if (options.help)
            std::cout << usage;
        if (options.version)
            std::cout << "CStyle " CSTYLE_VERSION "\n";
        if (options.list_styles)
        {
            for (const auto name : cstyle::config::styles())
                std::cout << name << '\n';
        }
        if (options.mode == Mode::generate)
        {
            try
            {
                const auto settings = options.config ? load_config(*options.config) : options.style.value_or(
                    cstyle::Settings{}
                );
                std::cout << cstyle::config::generate(settings);
            }
            catch (const std::exception& error)
            {
                std::cerr << error.what() << '\n';
                return 2;
            }
        }
        return std::cout ? 0 : 3;
    }
    bool discovery_failed = false;
    auto inputs = discover(options, discovery_failed);
    if (!apply_config(options, inputs))
        return 2;
    int status = discovery_failed ? 3 : 0;
    for (const auto& input : inputs)
        status = std::max(status, process(input, options));
    return status;
}
