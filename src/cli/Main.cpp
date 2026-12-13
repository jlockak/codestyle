#include "../config/Config.h"
#include "Files.h"
#include "Git.h"

#include <algorithm>
#include <charconv>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <iostream>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <fcntl.h>
#include <io.h>
#include <windows.h>

#include <shellapi.h>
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

Options arguments(const std::vector<std::string>& args)
{
    Options result;
    const auto count = static_cast<int>(args.size());
    std::optional<std::size_t> offset;
    std::optional<std::size_t> length;
    const auto set_mode = [&](Mode mode)
    {
        if (result.mode != Mode::print)
        {
            throw std::runtime_error("conflicting modes");
        }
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
            {
                throw std::runtime_error("duplicate option");
            }
            if (option == "--check")
            {
                set_mode(Mode::check);
            }
            else if (option == "--diff")
            {
                set_mode(Mode::diff);
            }
            else if (option == "--in-place")
            {
                set_mode(Mode::write);
            }
            else if (option == "--generate-config")
            {
                set_mode(Mode::generate);
            }
            else if (option == "--strict")
            {
                result.strict = true;
            }
            else if (option == "--recursive")
            {
                result.recursive = true;
            }
            else if (option == "--no-ignore")
            {
                result.no_ignore = true;
            }
            else if (option == "--changed")
            {
                result.changed = true;
            }
            else if (option == "--staged")
            {
                result.staged = true;
            }
            else if (option == "--verbose")
            {
                result.verbose = true;
            }
            else if (option == "--stats")
            {
                result.stats = true;
            }
            else if (option == "--explain")
            {
                result.explain = true;
            }
            else if (option.starts_with("--report="))
            {
                const auto fmt = option.substr(9);
                if (fmt != "json")
                {
                    throw std::runtime_error("unsupported report format " + std::string(fmt));
                }
                result.report_json = true;
            }
            else if (option == "--report")
            {
                throw std::runtime_error("use --report=json");
            }
            else if (option == "--stdin")
            {
                result.stdin_input = true;
            }
            else if (option == "--help")
            {
                result.help = true;
            }
            else if (option == "--version")
            {
                result.version = true;
            }
            else if (option == "--list-styles")
            {
                result.list_styles = true;
            }
            else if (option == "--config" || option == "--stdin-filename" || option == "--language" || option
                == "--style" || option == "--lines" || option == "--offset" || option == "--length" || option
                == "--jobs")
            {
                if (++i == count || std::string_view(args[i]).starts_with("--"))
                {
                    throw std::runtime_error("missing option value");
                }
                const std::string_view value = args[i];
                if (option == "--config")
                {
                    result.config = cstyle::cli::path_from_utf8(value);
                }
                else if (option == "--stdin-filename")
                {
                    if (value.empty())
                    {
                        throw std::runtime_error("invalid value for --stdin-filename");
                    }
                    result.stdin_filename = cstyle::cli::path_from_utf8(value);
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
                else if (option == "--lines")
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
                else if (value == "c")
                {
                    result.language = Language::c;
                }
                else if (value == "cpp")
                {
                    result.language = Language::cpp;
                }
                else
                {
                    throw std::runtime_error("expected language c or cpp");
                }
            }
            else
            {
                throw std::runtime_error("unknown option " + std::string(option));
            }
        }
        else if (flags && option == "-")
        {
            result.stdin_input = true;
        }
        else
        {
            result.paths.push_back(cstyle::cli::path_from_utf8(option));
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
    if (result.mode == Mode::generate)
    {
        const auto source = result.style || result.config;
        if (seen.size() != (source ? 2 : 1) || !result.paths.empty() || result.stdin_input || result.changed
            || result.staged || has_ranges || count != (source ? 4 : 2))
        {
            throw std::runtime_error("--generate-config accepts only --style or --config");
        }
    }
    else if (result.help || result.version || result.list_styles)
    {
        if (count != 2)
        {
            throw std::runtime_error("this option must be used alone");
        }
    }
    else if (result.changed || result.staged)
    {
        if (!result.paths.empty() || result.recursive || result.stdin_input || has_ranges)
        {
            throw std::runtime_error(
                "--changed and --staged cannot be combined with files, recursion, stdin, or ranges"
            );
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
    else if (result.stdin_input)
    {
        if (!result.paths.empty() || result.recursive || result.mode == Mode::write)
        {
            throw std::runtime_error("stdin conflicts with files, recursion, or writing");
        }
    }
    else if (result.paths.empty() || (result.mode == Mode::print && (result.paths.size() != 1 || result.recursive)))
    {
        throw std::runtime_error("multiple files and recursion require an explicit mode");
    }
    if (has_ranges && (result.recursive || result.paths.size() > 1))
    {
        throw std::runtime_error("range formatting requires a single file or stdin");
    }
    return result;
}

std::optional<Language> detect(const fs::path& path)
{
    auto suffix = path.extension().string();
    if (suffix == ".c")
    {
        return Language::c;
    }
    for (auto& c : suffix)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c += 'a' - 'A';
        }
    }
    if (suffix == ".c" || suffix == ".cc" || suffix == ".cpp" || suffix == ".cxx" || suffix == ".c++" || suffix == ".h"
        || suffix == ".hh" || suffix == ".hpp" || suffix == ".hxx" || suffix == ".h++" || suffix == ".ipp" || suffix
        == ".ixx")
    {
        return Language::cpp;
    }
    return {};
}
struct Input
{
    fs::path path;
    std::string label;
    Language language;
    cstyle::Settings settings;
    std::string config_source = "defaults";
    std::optional<std::string> staged_bytes;
    bool stdin_input = false;
    bool ignored = false;
};

struct Discovery
{
    fs::path repo_root;
    std::vector<Input> inputs;
    std::vector<fs::path> ignored;
    std::vector<cstyle::cli::PathError> errors;
    std::size_t discovered_count = 0;
    bool failed = false;
};

enum class OutcomeStatus
{
    clean, changed, refused, failed
};

struct FileOutcome
{
    std::string path;
    std::string language;
    OutcomeStatus status = OutcomeStatus::clean;
    std::string config_source = "defaults";
    std::vector<cstyle::Diagnostic> diagnostics;
    std::vector<cstyle::Explanation> explanations;
};

struct RunSummary
{
    std::size_t discovered = 0;
    std::size_t ignored = 0;
    std::size_t processed = 0;
    std::size_t clean = 0;
    std::size_t changed = 0;
    std::size_t refused = 0;
    std::size_t failed = 0;
    long long elapsed_ms = 0;
    std::vector<std::string> ignored_paths;
    std::vector<FileOutcome> files;
};
bool consider_file(const fs::path& path, bool explicit_path)
{
    return explicit_path || detect(path).has_value();
}

Discovery discover(const Options& options)
{
    Discovery discovery;
    std::ostringstream err_stream;
    std::ostream& err_out = (options.report_json && !options.verbose) ? static_cast<std::ostream
        &>(err_stream) : std::cerr;
    if (options.changed || options.staged)
    {
        auto git_sel = cstyle::cli::collect_git_paths(options.staged, options.no_ignore, consider_file, err_out);
        discovery.repo_root = std::move(git_sel.repo_root);
        discovery.discovered_count = git_sel.discovered_count;
        discovery.ignored = std::move(git_sel.ignored);
        discovery.errors = std::move(git_sel.errors);
        discovery.failed = git_sel.failed;
        for (auto& item : git_sel.selected)
        {
            const auto detected = detect(item.abs_path);
            const auto language = options.language ? options.language : detected;
            if (!language)
            {
                continue;
            }
            discovery.inputs.push_back(
                {
                    std::move(item.abs_path),
                    std::move(item.repo_rel_path),
                    *language,
                    {},
                    "defaults",
                    std::move(item.staged_bytes),
                    false,
                    false
                }
            );
        }
        return discovery;
    }
    if (options.stdin_input)
    {
        discovery.discovered_count = 1;
        if (!options.stdin_filename)
        {
            discovery.inputs.push_back(
                {{}, "<stdin>", options.language.value_or(Language::cpp), {}, "defaults", std::nullopt, true, false}
            );
            return discovery;
        }
        cstyle::cli::IgnoreMatcher matcher(fs::current_path(), options.no_ignore);
        const bool is_ignored = matcher.is_ignored(*options.stdin_filename, false);
        const auto language = options.language ? options.language : detect(*options.stdin_filename);
        if (!language && !is_ignored)
        {
            const std::string label = cstyle::cli::utf8_path(*options.stdin_filename);
            err_out << label << ": unknown extension, supply --language\n";
            discovery.errors.push_back({*options.stdin_filename, "unknown extension, supply --language"});
            discovery.failed = true;
            return discovery;
        }
        if (is_ignored)
        {
            discovery.ignored.push_back(*options.stdin_filename);
        }
        discovery.inputs.push_back(
            {
                *options.stdin_filename,
                cstyle::cli::utf8_path(*options.stdin_filename),
                language.value_or(Language::cpp),
                {},
                "defaults",
                std::nullopt,
                true,
                is_ignored
            }
        );
        return discovery;
    }
    auto selected = cstyle::cli::collect_paths(
        options.paths,
        options.recursive,
        options.no_ignore,
        consider_file,
        err_out
    );
    discovery.discovered_count = selected.discovered_count;
    discovery.ignored = std::move(selected.ignored);
    discovery.errors = std::move(selected.errors);
    discovery.failed = selected.failed;
    for (const auto& item : selected.selected)
    {
        const auto detected = detect(item.path);
        const auto language = options.language ? options.language : detected;
        if (!language)
        {
            const std::string label = cstyle::cli::utf8_path(item.path);
            err_out << label << ": unknown extension, supply --language\n";
            discovery.errors.push_back({item.path, "unknown extension, supply --language"});
            discovery.failed = true;
            continue;
        }
        discovery.inputs.push_back(
            {item.path, cstyle::cli::utf8_path(item.path), *language, {}, "defaults", std::nullopt, false, false}
        );
    }
    if (discovery.inputs.empty() && discovery.ignored.empty() && !discovery.failed)
    {
        err_out << "No C or C++ input files found\n";
        discovery.errors.push_back({{}, "No C or C++ input files found"});
        discovery.failed = true;
    }
    return discovery;
}

std::optional<fs::path> lookup(fs::path dir)
{
    for (;;)
    {
        auto candidate = dir / ".cstyle";
        std::error_code ec;
        if (const auto status = fs::symlink_status(candidate, ec); !ec && fs::exists(status))
        {
            return candidate;
        }
        if (!dir.has_relative_path())
        {
            return {};
        }
        dir = dir.parent_path();
    }
}

cstyle::Settings load_config(const fs::path& path)
{
    try
    {
        if (!fs::is_regular_file(path))
        {
            throw std::runtime_error("expected a configuration file");
        }
        cstyle::Settings settings;
        std::string error;
        if (!cstyle::config::parse(cstyle::cli::read(path), settings, error))
        {
            throw std::runtime_error(error);
        }
        return settings;
    }
    catch (const std::exception& error)
    {
        throw std::runtime_error(cstyle::cli::utf8_path(path) + ": " + error.what());
    }
}

bool apply_config(const Options& options, Discovery& discovery)
{
    auto& inputs = discovery.inputs;
    try
    {
        if (options.style)
        {
            const std::string source = "preset:" + options.style_name.value_or("custom");
            for (auto& input : inputs)
            {
                input.settings = *options.style;
                input.config_source = source;
            }
            return true;
        }
        if (options.config)
        {
            const auto settings = load_config(*options.config);
            const std::string source = cstyle::cli::utf8_path(*options.config);
            for (auto& input : inputs)
            {
                input.settings = settings;
                input.config_source = source;
            }
            return true;
        }
        std::map<fs::path, cstyle::Settings> cache;
        std::map<std::string, std::optional<cstyle::Settings>> staged_cache;
        bool valid = true;
        for (auto& input : inputs)
        {
            if (input.ignored)
            {
                continue;
            }
            try
            {
                if (options.staged && !discovery.repo_root.empty())
                {
                    auto cur = input.path.parent_path().lexically_normal();
                    const auto root_key = cstyle::cli::canonical_path_key(discovery.repo_root);
                    std::optional<cstyle::Settings> found;
                    std::string found_rel;
                    for (;;)
                    {
                        auto rel = cstyle::cli::utf8_path(cur.lexically_relative(discovery.repo_root));
                        if (rel == ".")
                        {
                            rel.clear();
                        }
                        while (!rel.empty() && rel.back() == '/')
                        {
                            rel.pop_back();
                        }
                        const std::string cfg_rel = rel.empty() ? ".cstyle" : rel + "/.cstyle";
                        auto it = staged_cache.find(cfg_rel);
                        if (it == staged_cache.end())
                        {
                            std::optional<cstyle::Settings> parsed;
                            if (auto blob = cstyle::cli::read_git_index_blob(discovery.repo_root, cfg_rel))
                            {
                                cstyle::Settings s;
                                std::string error;
                                if (!cstyle::config::parse(*blob, s, error))
                                {
                                    throw std::runtime_error(cfg_rel + ": " + error);
                                }
                                parsed = std::move(s);
                            }
                            it = staged_cache.emplace(cfg_rel, std::move(parsed)).first;
                        }
                        if (it->second)
                        {
                            found = it->second;
                            found_rel = cfg_rel;
                            break;
                        }
                        if (cstyle::cli::canonical_path_key(cur) == root_key || !cur.has_relative_path())
                        {
                            break;
                        }
                        cur = cur.parent_path();
                    }
                    if (!found)
                    {
                        if (options.strict)
                        {
                            throw std::runtime_error("strict mode requires a staged .cstyle file");
                        }
                        continue;
                    }
                    input.settings = *found;
                    input.config_source = "index:" + found_rel;
                    continue;
                }
                const auto dir = input.path.empty() ? fs::current_path() : fs::absolute(input.path).parent_path();
                const auto config = lookup(dir.lexically_normal());
                if (!config)
                {
                    if (options.strict)
                    {
                        throw std::runtime_error("strict mode requires a .cstyle file");
                    }
                    continue;
                }
                auto existing = cache.find(*config);
                if (existing == cache.end())
                {
                    existing = cache.emplace(*config, load_config(*config)).first;
                }
                input.settings = existing->second;
                input.config_source = cstyle::cli::utf8_path(*config);
            }
            catch (const std::exception& error)
            {
                std::cerr << input.label << ": " << error.what() << '\n';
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

std::string_view status_name(OutcomeStatus status)
{
    switch (status)
    {
        case OutcomeStatus::clean:
            return "clean";
        case OutcomeStatus::changed:
            return "changed";
        case OutcomeStatus::refused:
            return "refused";
        case OutcomeStatus::failed:
            return "failed";
    }
    return "failed";
}

std::string_view diagnostic_code(std::string_view message, OutcomeStatus status)
{
    if (status == OutcomeStatus::changed)
    {
        return "CSTYLE_FORMAT_DIFFERS";
    }
    if (status == OutcomeStatus::failed)
    {
        if (message.find("merge conflict") != message.npos)
        {
            return "CSTYLE_CONFLICT_ERROR";
        }
        if (message.find("unknown extension") != message.npos)
        {
            return "CSTYLE_EXTENSION_ERROR";
        }
        return "CSTYLE_IO_ERROR";
    }
    if (message.find("invalid token") != message.npos || message.find("NUL byte") != message.npos
        || message.find("trigraphs") != message.npos || message.find("escaped newline") != message.npos)
    {
        return "CSTYLE_LEX_ERROR";
    }
    if (message.find("conditional ") != message.npos || message.find("directive") != message.npos)
    {
        return "CSTYLE_PREPROCESSOR_SCOPE";
    }
    if (message.find("cstyle:") != message.npos || message.find("excluded region") != message.npos)
    {
        return "CSTYLE_EXCLUSION_ERROR";
    }
    if (message.find("range") != message.npos)
    {
        return "CSTYLE_RANGE_ERROR";
    }
    if (message.find("line-dependent") != message.npos)
    {
        return "CSTYLE_LINE_SENSITIVE";
    }
    if (message.find("validation failed") != message.npos)
    {
        return "CSTYLE_VALIDATION_FAILED";
    }
    return "CSTYLE_SYNTAX_ERROR";
}

void append_json_string(std::string& out, std::string_view text)
{
    out.push_back('"');
    for (const unsigned char ch : text)
    {
        switch (ch)
        {
            case '"':
                out.append("\\\"");
                break;
            case '\\':
                out.append("\\\\");
                break;
            case '\b':
                out.append("\\b");
                break;
            case '\f':
                out.append("\\f");
                break;
            case '\n':
                out.append("\\n");
                break;
            case '\r':
                out.append("\\r");
                break;
            case '\t':
                out.append("\\t");
                break;
            default:
                if (ch < 0x20)
                {
                    char buf[7];
                    std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(ch));
                    out.append(buf);
                }
                else
                {
                    out.push_back(static_cast<char>(ch));
                }
                break;
        }
    }
    out.push_back('"');
}

std::string render_json_report(const RunSummary& summary)
{
    std::string out;
    out.append("{\n  \"schema_version\": 1,\n  \"tool\": \"CStyle\",\n  \"version\": ");
    append_json_string(out, CSTYLE_VERSION);
    out.append(",\n  \"mode\": \"check\",\n  \"totals\": {\n");
    out.append("    \"discovered\": " + std::to_string(summary.discovered) + ",\n");
    out.append("    \"ignored\": " + std::to_string(summary.ignored) + ",\n");
    out.append("    \"processed\": " + std::to_string(summary.processed) + ",\n");
    out.append("    \"clean\": " + std::to_string(summary.clean) + ",\n");
    out.append("    \"changed\": " + std::to_string(summary.changed) + ",\n");
    out.append("    \"refused\": " + std::to_string(summary.refused) + ",\n");
    out.append("    \"failed\": " + std::to_string(summary.failed) + ",\n");
    out.append("    \"elapsed_ms\": " + std::to_string(summary.elapsed_ms) + "\n  },\n  \"ignored\": [");
    for (std::size_t i = 0; i < summary.ignored_paths.size(); ++i)
    {
        if (i > 0)
        {
            out.push_back(',');
        }
        out.append("\n    ");
        append_json_string(out, summary.ignored_paths[i]);
    }
    out.append(summary.ignored_paths.empty() ? "],\n  \"files\": [" : "\n  ],\n  \"files\": [");
    for (std::size_t i = 0; i < summary.files.size(); ++i)
    {
        const auto& f = summary.files[i];
        if (i > 0)
        {
            out.push_back(',');
        }
        out.append("\n    {\n      \"path\": ");
        append_json_string(out, f.path);
        out.append(",\n      \"language\": ");
        append_json_string(out, f.language);
        out.append(",\n      \"status\": ");
        append_json_string(out, status_name(f.status));
        out.append(",\n      \"config\": ");
        append_json_string(out, f.config_source);
        out.append(",\n      \"diagnostics\": [");
        for (std::size_t d = 0; d < f.diagnostics.size(); ++d)
        {
            const auto& diag = f.diagnostics[d];
            if (d > 0)
            {
                out.push_back(',');
            }
            out.append("\n        {\"code\": ");
            append_json_string(out, diagnostic_code(diag.message, f.status));
            out.append(", \"line\": " + std::to_string(diag.line));
            out.append(", \"column\": " + std::to_string(diag.column));
            out.append(", \"message\": ");
            append_json_string(out, diag.message);
            out.push_back('}');
        }
        out.append(f.diagnostics.empty() ? "],\n      \"explanations\": [" : "\n      ],\n      \"explanations\": [");
        for (std::size_t e = 0; e < f.explanations.size(); ++e)
        {
            const auto& ex = f.explanations[e];
            if (e > 0)
            {
                out.push_back(',');
            }
            out.append("\n        {\"line\": " + std::to_string(ex.line));
            out.append(", \"column\": " + std::to_string(ex.column));
            out.append(", \"rule\": ");
            append_json_string(out, ex.rule);
            out.append(", \"setting\": ");
            append_json_string(out, ex.setting);
            out.push_back('}');
        }
        out.append(f.explanations.empty() ? "]\n    }" : "\n      ]\n    }");
    }
    out.append(summary.files.empty() ? "]\n}\n" : "\n  ]\n}\n");
    return out;
}
struct ProcessedSlot
{
    int exit_code = 0;
    FileOutcome outcome;
    std::string stdout_bytes;
    std::string stderr_bytes;
};
ProcessedSlot process_input(const Input& input, const Options& options, std::mutex* write_mutex = nullptr)
{
    ProcessedSlot slot;
    const auto mode = options.mode;
    const auto stdin_input = input.stdin_input;
    const auto& label = input.label;
    const bool quiet_stderr = options.report_json && !options.verbose;
    slot.outcome.path = label;
    slot.outcome.language = input.language == Language::c ? "c" : "cpp";
    slot.outcome.config_source = input.config_source;
    std::ostringstream stdout_stream;
    std::ostringstream stderr_stream;
    const auto finalize_streams = [&]()
    {
        slot.stdout_bytes = stdout_stream.str();
        slot.stderr_bytes = stderr_stream.str();
    };
    try
    {
        if (input.ignored)
        {
            if (stdin_input)
            {
                const auto original = cstyle::cli::read(std::cin);
                if (mode == Mode::print)
                {
                    stdout_stream << original;
                }
            }
            finalize_streams();
            return slot;
        }
        if (options.verbose)
        {
            stderr_stream << label << ": language=" << slot.outcome.language << " config=" << input.config_source
                << '\n';
        }
        std::unique_lock<std::mutex> write_lock;
        if (write_mutex)
        {
            write_lock = std::unique_lock<std::mutex>(*write_mutex);
        }
        if (!stdin_input && !input.staged_bytes && (cstyle::cli::symlink_in_path(input.path)
            || !fs::is_regular_file(input.path)))
        {
            throw std::runtime_error("input is no longer a regular file");
        }
        const auto timestamp = mode == Mode::write ? fs::last_write_time(input.path) : fs::file_time_type{};
        const auto original = input.staged_bytes ? *input.staged_bytes : (stdin_input ? cstyle::cli::read(std::cin) : cstyle::cli::read(
            input.path
        ));
        const auto result = cstyle::format(
            original,
            input.language,
            input.settings,
            options.line_ranges,
            options.byte_ranges,
            options.explain
        );
        slot.outcome.diagnostics = result.diagnostics;
        slot.outcome.explanations = result.explanations;
        if (!quiet_stderr)
        {
            for (const auto& entry : result.diagnostics)
            {
                stderr_stream << label << ':' << entry.line << ':' << entry.column << ": " << entry.message << '\n';
            }
        }
        if (options.explain && !options.report_json)
        {
            for (const auto& ex : result.explanations)
            {
                stderr_stream << label << ':' << ex.line << ':' << ex.column << ": explain " << ex.rule << " ("
                    << ex.setting << ")\n";
            }
        }
        if (mode == Mode::print)
        {
            stdout_stream << result.bytes;
        }
        if (!result.safe())
        {
            slot.outcome.status = OutcomeStatus::refused;
            if (options.verbose && !result.diagnostics.empty())
            {
                stderr_stream << label << ": outcome=refused (" << result.diagnostics.front().message << ")\n";
            }
            slot.exit_code = 3;
            finalize_streams();
            return slot;
        }
        if (result.bytes == original)
        {
            slot.outcome.status = OutcomeStatus::clean;
            if (options.verbose)
            {
                stderr_stream << label << ": outcome=clean\n";
            }
            finalize_streams();
            return slot;
        }
        slot.outcome.status = OutcomeStatus::changed;
        if (mode == Mode::check)
        {
            slot.outcome.diagnostics.push_back({0, 1, 1, "formatting differs"});
            if (!quiet_stderr)
            {
                stderr_stream << label << ": formatting differs\n";
            }
        }
        if (options.verbose)
        {
            stderr_stream << label << ": outcome=changed\n";
        }
        if (mode == Mode::diff)
        {
            cstyle::cli::diff(stdout_stream, label, original, result.bytes);
        }
        if (mode == Mode::write)
        {
            cstyle::cli::replace(input.path, original, result.bytes, timestamp);
        }
        slot.exit_code = mode == Mode::check || mode == Mode::diff ? 1 : 0;
        finalize_streams();
        return slot;
    }
    catch (const std::exception& error)
    {
        slot.outcome.status = OutcomeStatus::failed;
        slot.outcome.diagnostics.push_back({0, 1, 1, error.what()});
        if (!quiet_stderr)
        {
            stderr_stream << label << ": " << error.what() << '\n';
        }
        slot.exit_code = 3;
        finalize_streams();
        return slot;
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
        options = arguments(command_args(argc, argv));
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n' << usage;
        return 2;
    }
    if (options.help || options.version || options.list_styles || options.mode == Mode::generate)
    {
        if (options.help)
        {
            std::cout << usage;
        }
        if (options.version)
        {
            std::cout << "CStyle " CSTYLE_VERSION "\n";
        }
        if (options.list_styles)
        {
            for (const auto name : cstyle::config::styles())
            {
                std::cout << name << '\n';
            }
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
    const auto start_clock = std::chrono::steady_clock::now();
    auto discovery = discover(options);
    if (!apply_config(options, discovery))
    {
        return 2;
    }
    RunSummary summary;
    for (const auto& ig : discovery.ignored)
    {
        summary.ignored_paths.push_back(cstyle::cli::utf8_path(ig));
    }
    summary.ignored = summary.ignored_paths.size();
    if (options.verbose)
    {
        std::cerr << "discovery: selected=" << discovery.inputs.size() << " ignored=" << summary.ignored << " errors="
            << discovery.errors.size() << '\n';
        for (const auto& ig : summary.ignored_paths)
        {
            std::cerr << "ignored: " << ig << '\n';
        }
    }
    int status = discovery.failed ? 3 : 0;
    for (const auto& err : discovery.errors)
    {
        FileOutcome failed_outcome;
        failed_outcome.path = err.path.empty() ? std::string("<discovery>") : cstyle::cli::utf8_path(err.path);
        failed_outcome.language = options.language ? (*options.language == Language::c ? "c" : "cpp") : "";
        failed_outcome.status = OutcomeStatus::failed;
        failed_outcome.config_source = "none";
        failed_outcome.diagnostics.push_back({0, 1, 1, err.message});
        summary.files.push_back(std::move(failed_outcome));
        ++summary.failed;
    }
    const auto emit_slot = [&](std::size_t index, ProcessedSlot slot)
    {
        if (!slot.stderr_bytes.empty())
        {
            std::cerr << slot.stderr_bytes << std::flush;
        }
        if (!slot.stdout_bytes.empty())
        {
            std::cout << slot.stdout_bytes << std::flush;
            if (!std::cout)
            {
                status = 3;
                return;
            }
        }
        status = std::max(status, slot.exit_code);
        if (discovery.inputs[index].ignored)
        {
            return;
        }
        switch (slot.outcome.status)
        {
            case OutcomeStatus::clean:
                ++ summary.clean;
                break;
            case OutcomeStatus::changed:
                ++ summary.changed;
                break;
            case OutcomeStatus::refused:
                ++ summary.refused;
                break;
            case OutcomeStatus::failed:
                ++ summary.failed;
                break;
        }
        if (options.report_json)
        {
            summary.files.push_back(std::move(slot.outcome));
        }
    };
    const std::size_t input_count = discovery.inputs.size();
    const std::size_t workers = (options.stdin_input || input_count <= 1) ? 1 : std::min(options.jobs, input_count);
    if (workers <= 1)
    {
        for (std::size_t i = 0; i < input_count; ++i)
        {
            emit_slot(i, process_input(discovery.inputs[i], options));
        }
    }
    else
    {
        std::unordered_map<std::string, std::unique_ptr<std::mutex>> write_mutex_map;
        std::vector<std::mutex*> write_mutexes(input_count, nullptr);
        if (options.mode == Mode::write)
        {
            for (std::size_t i = 0; i < input_count; ++i)
            {
                if (discovery.inputs[i].ignored || discovery.inputs[i].stdin_input)
                {
                    continue;
                }
                const auto key = cstyle::cli::canonical_path_key(discovery.inputs[i].path);
                auto& ptr = write_mutex_map[key];
                if (!ptr)
                {
                    ptr = std::make_unique<std::mutex>();
                }
                write_mutexes[i] = ptr.get();
            }
        }
        const std::size_t window = workers * 4;
        std::vector<std::optional<ProcessedSlot>> ring(window);
        std::mutex queue_mutex;
        std::condition_variable cv_work;
        std::condition_variable cv_emit;
        std::size_t next_dispatch = 0;
        std::size_t next_emit = 0;
        bool stop = false;
        auto worker_fn = [&]()
        {
            for (;;)
            {
                std::size_t idx = 0;
                {
                    std::unique_lock<std::mutex> lock(queue_mutex);
                    cv_work.wait(lock, [&]()
                    {
                        return stop || (next_dispatch < input_count && (next_dispatch - next_emit) < window);
                    });
                    if (stop)
                    {
                        return;
                    }
                    if (next_dispatch >= input_count || (next_dispatch - next_emit) >= window)
                    {
                        continue;
                    }
                    idx = next_dispatch++;
                }
                ProcessedSlot slot = process_input(discovery.inputs[idx], options, write_mutexes[idx]);
                {
                    std::lock_guard<std::mutex> lock(queue_mutex);
                    ring[idx % window] = std::move(slot);
                }
                cv_emit.notify_one();
            }
        };
        std::vector<std::thread> pool;
        pool.reserve(workers);
        for (std::size_t w = 0; w < workers; ++w)
        {
            pool.emplace_back(worker_fn);
        }
        while (next_emit < input_count)
        {
            ProcessedSlot slot;
            {
                std::unique_lock<std::mutex> lock(queue_mutex);
                cv_emit.wait(lock, [&]()
                {
                    return ring[next_emit % window].has_value();
                });
                slot = std::move(*ring[next_emit % window]);
                ring[next_emit % window].reset();
                ++next_emit;
            }
            cv_work.notify_all();
            emit_slot(next_emit - 1, std::move(slot));
        }
        {
            std::lock_guard<std::mutex> lock(queue_mutex);
            stop = true;
        }
        cv_work.notify_all();
        for (auto& t : pool)
        {
            t.join();
        }
    }
    summary.processed = summary.clean + summary.changed + summary.refused + summary.failed;
    summary.discovered = summary.processed + summary.ignored;
    std::sort(summary.files.begin(), summary.files.end(), [](const auto& a, const auto& b)
    {
        return a.path < b.path;
    });
    summary.elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_clock
    ).count();
    if (options.report_json)
    {
        std::cout << render_json_report(summary) << std::flush;
        if (!std::cout)
        {
            return 3;
        }
    }
    if (options.stats)
    {
        std::cerr << "stats: discovered=" << summary.discovered << " ignored=" << summary.ignored << " processed="
            << summary.processed << " clean=" << summary.clean << " changed=" << summary.changed << " refused="
            << summary.refused << " failed=" << summary.failed << " elapsed=" << summary.elapsed_ms << "ms\n";
    }
    return status;
}
