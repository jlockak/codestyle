#include "../config/Config.h"
#include "Files.h"

#include <algorithm>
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
    Mode mode = Mode::print;
    bool stdin_input = false;
    bool strict = false;
    bool recursive = false;
    bool help = false;
    bool version = false;
    bool list_styles = false;
};
constexpr std::string_view usage = R"(Usage: cstyle [--check|--diff|--in-place] [--strict] [--config PATH|--style NAME]
              [--language c|cpp] [--recursive] FILE...
       cstyle --stdin [--language c|cpp] [--config PATH|--style NAME] [--strict] [--check|--diff]
       cstyle [--style NAME|--config PATH] --generate-config
       cstyle --list-styles | --version | --help
)";
Options arguments(int count, char** args)
{
    Options result;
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
            if (!seen.insert(option).second)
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
            else if (option == "--config" || option == "--language" || option == "--style")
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
    if (result.style && (result.config || result.strict))
        throw std::runtime_error("--style conflicts with --config and --strict");
    if (result.mode == Mode::generate)
    {
        const auto source = result.style || result.config;
        if (seen.size() != (source ? 2 : 1) || !result.paths.empty() || result.stdin_input || count != (source ? 4 : 2))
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

int process(const Input& input, Mode mode)
{
    const auto stdin_input = input.path.empty();
    const auto label = stdin_input ? "<stdin>" : input.path.generic_string();
    try
    {
        if (!stdin_input && (cstyle::cli::symlink_in_path(input.path) || !fs::is_regular_file(input.path)))
            throw std::runtime_error("input is no longer a regular file");
        const auto timestamp = mode == Mode::write ? fs::last_write_time(input.path) : fs::file_time_type{};
        const auto original = stdin_input ? cstyle::cli::read(std::cin) : cstyle::cli::read(input.path);
        const auto result = cstyle::format(original, input.language, input.settings);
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
        status = std::max(status, process(input, options.mode));
    return status;
}
