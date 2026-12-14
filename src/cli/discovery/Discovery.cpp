#include "cli/discovery/Discovery.h"

#include "config/Config.h"
#include "cli/discovery/Git.h"

#include <algorithm>
#include <array>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace cstyle::cli
{
namespace
{
using namespace std::literals;
constexpr std::array cpp_extensions = {
    ".c"sv,
    ".cc"sv,
    ".cpp"sv,
    ".cxx"sv,
    ".c++"sv,
    ".h"sv,
    ".hh"sv,
    ".hpp"sv,
    ".hxx"sv,
    ".h++"sv,
    ".ipp"sv,
    ".ixx"sv,
};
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
    if (std::find(cpp_extensions.begin(), cpp_extensions.end(), suffix) != cpp_extensions.end())
    {
        return Language::cpp;
    }
    return {};
}

bool consider_file(const fs::path& path, bool explicit_path)
{
    return explicit_path || detect(path).has_value();
}

Discovery discover_git(const Options& options, std::ostream& err_out)
{
    Discovery discovery;
    auto git_sel = collect_git_paths(options.staged, options.no_ignore, consider_file, err_out);
    discovery.repo_root = std::move(git_sel.repo_root);
    discovery.discovered_count = git_sel.discovered_count;
    discovery.ignored = std::move(git_sel.ignored);
    discovery.errors = std::move(git_sel.errors);
    discovery.failed = git_sel.failed;
    for (auto& item : git_sel.selected)
    {
        const auto language = options.language ? options.language : detect(item.abs_path);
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

Discovery discover_stdin(const Options& options, std::ostream& err_out)
{
    Discovery discovery;
    discovery.discovered_count = 1;
    if (!options.stdin_filename)
    {
        discovery.inputs.push_back(
            {{}, "<stdin>", options.language.value_or(Language::cpp), {}, "defaults", std::nullopt, true, false}
        );
        return discovery;
    }
    IgnoreMatcher matcher(fs::current_path(), options.no_ignore);
    const bool is_ignored = matcher.is_ignored(*options.stdin_filename, false);
    const auto language = options.language ? options.language : detect(*options.stdin_filename);
    if (!language && !is_ignored)
    {
        const std::string label = utf8_path(*options.stdin_filename);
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
            utf8_path(*options.stdin_filename),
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

Discovery discover_filesystem(const Options& options, std::ostream& err_out)
{
    Discovery discovery;
    auto selected = collect_paths(options.paths, options.recursive, options.no_ignore, consider_file, err_out);
    discovery.discovered_count = selected.discovered_count;
    discovery.ignored = std::move(selected.ignored);
    discovery.errors = std::move(selected.errors);
    discovery.failed = selected.failed;
    for (const auto& item : selected.selected)
    {
        const auto language = options.language ? options.language : detect(item.path);
        if (!language)
        {
            const std::string label = utf8_path(item.path);
            err_out << label << ": unknown extension, supply --language\n";
            discovery.errors.push_back({item.path, "unknown extension, supply --language"});
            discovery.failed = true;
            continue;
        }
        discovery.inputs.push_back(
            {item.path, utf8_path(item.path), *language, {}, "defaults", std::nullopt, false, false}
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

std::optional<fs::path> lookup_config(fs::path dir)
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

std::string relative_repo_config(const fs::path& dir, const fs::path& repo_root)
{
    auto rel = utf8_path(dir.lexically_relative(repo_root));
    if (rel == ".")
    {
        rel.clear();
    }
    while (!rel.empty() && rel.back() == '/')
    {
        rel.pop_back();
    }
    return rel.empty() ? ".cstyle" : rel + "/.cstyle";
}

std::optional<cstyle::Settings> load_staged_blob_config(
    const fs::path& repo_root,
    const std::string& cfg_rel,
    std::map<std::string,
    std::optional<cstyle::Settings>>& staged_cache
)
{
    auto it = staged_cache.find(cfg_rel);
    if (it != staged_cache.end())
    {
        return it->second;
    }
    std::optional<cstyle::Settings> parsed;
    if (auto blob = read_git_index_blob(repo_root, cfg_rel))
    {
        cstyle::Settings s;
        std::string error;
        if (!cstyle::config::parse(*blob, s, error))
        {
            throw std::runtime_error(cfg_rel + ": " + error);
        }
        parsed = std::move(s);
    }
    return staged_cache.emplace(cfg_rel, std::move(parsed)).first->second;
}

void resolve_staged_config(
    const Options& options,
    const fs::path& repo_root,
    std::map<std::string,
    std::optional<cstyle::Settings>>& staged_cache,
    Input& input
)
{
    auto cur = input.path.parent_path().lexically_normal();
    const auto root_key = canonical_path_key(repo_root);
    for (;;)
    {
        const std::string cfg_rel = relative_repo_config(cur, repo_root);
        if (const auto found = load_staged_blob_config(repo_root, cfg_rel, staged_cache))
        {
            input.settings = *found;
            input.config_source = "index:" + cfg_rel;
            return;
        }
        if (canonical_path_key(cur) == root_key || !cur.has_relative_path())
        {
            break;
        }
        cur = cur.parent_path();
    }
    if (options.strict)
    {
        throw std::runtime_error("strict mode requires a staged .cstyle file");
    }
}

void resolve_disk_config(const Options& options, std::map<fs::path, cstyle::Settings>& cache, Input& input)
{
    const auto dir = input.path.empty() ? fs::current_path() : fs::absolute(input.path).parent_path();
    const auto config = lookup_config(dir.lexically_normal());
    if (!config)
    {
        if (options.strict)
        {
            throw std::runtime_error("strict mode requires a .cstyle file");
        }
        return;
    }
    auto existing = cache.find(*config);
    if (existing == cache.end())
    {
        existing = cache.emplace(*config, load_config(*config)).first;
    }
    input.settings = existing->second;
    input.config_source = utf8_path(*config);
}

void assign_uniform_config(std::vector<Input>& inputs, const cstyle::Settings& settings, const std::string& source)
{
    for (auto& input : inputs)
    {
        input.settings = settings;
        input.config_source = source;
    }
}

bool apply_explicit_config(const Options& options, std::vector<Input>& inputs)
{
    try
    {
        if (options.style)
        {
            assign_uniform_config(inputs, *options.style, "preset:" + options.style_name.value_or("custom"));
            return true;
        }
        const auto settings = load_config(*options.config);
        assign_uniform_config(inputs, settings, utf8_path(*options.config));
        return true;
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n';
        return false;
    }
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
        if (!cstyle::config::parse(read(path), settings, error))
        {
            throw std::runtime_error(error);
        }
        return settings;
    }
    catch (const std::exception& error)
    {
        throw std::runtime_error(utf8_path(path) + ": " + error.what());
    }
}

Discovery discover_inputs(const Options& options)
{
    std::ostringstream err_stream;
    std::ostream& err_out = (options.report_json && !options.verbose) ? static_cast<std::ostream
        &>(err_stream) : std::cerr;
    if (options.changed || options.staged)
    {
        return discover_git(options, err_out);
    }
    if (options.stdin_input)
    {
        return discover_stdin(options, err_out);
    }
    return discover_filesystem(options, err_out);
}

bool apply_config(const Options& options, Discovery& discovery)
{
    if (options.style || options.config)
    {
        return apply_explicit_config(options, discovery.inputs);
    }
    std::map<fs::path, cstyle::Settings> cache;
    std::map<std::string, std::optional<cstyle::Settings>> staged_cache;
    bool valid = true;
    for (auto& input : discovery.inputs)
    {
        if (input.ignored)
        {
            continue;
        }
        try
        {
            if (options.staged && !discovery.repo_root.empty())
            {
                resolve_staged_config(options, discovery.repo_root, staged_cache, input);
            }
            else
            {
                resolve_disk_config(options, cache, input);
            }
        }
        catch (const std::exception& error)
        {
            std::cerr << input.label << ": " << error.what() << '\n';
            valid = false;
        }
    }
    return valid;
}
}
