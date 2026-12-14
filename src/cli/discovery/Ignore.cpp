#include "cli/discovery/Files.h"
#include "cli/discovery/IgnoreMatch.h"

#include <algorithm>
#include <cctype>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::cli
{
namespace
{
bool path_starts_with(const fs::path& child, const fs::path& ancestor)
{
    const auto c = canonical_path_key(child);
    auto a = canonical_path_key(ancestor);
    while (a.size() > 1 && a.back() == '/')
    {
        a.pop_back();
    }
    if (c == a)
    {
        return true;
    }
    if (a == "/")
    {
        return c.starts_with('/');
    }
    return c.size() > a.size() && c.starts_with(a) && c[a.size()] == '/';
}

std::string_view trim_ignore_line(std::string_view line)
{
    while (!line.empty() && line.back() == '\r')
    {
        line.remove_suffix(1);
    }
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t') && !is_escaped_at(line, line.size() - 1))
    {
        line.remove_suffix(1);
    }
    if (line.empty() || line.front() == '#')
    {
        return {};
    }
    if (line.find_first_not_of(" \t") == line.npos)
    {
        return {};
    }
    return line;
}

bool has_unescaped_slash(std::string_view line)
{
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '\\' && i + 1 < line.size())
        {
            ++i;
        }
        else if (line[i] == '/')
        {
            return true;
        }
    }
    return false;
}

std::vector<IgnoreRule::Segment> split_rule_segments(std::string_view line)
{
    std::vector<IgnoreRule::Segment> segments;
    std::size_t start = 0;
    for (std::size_t i = 0; i <= line.size(); ++i)
    {
        if (i < line.size() && line[i] == '\\' && i + 1 < line.size())
        {
            ++i;
            continue;
        }
        if (i == line.size() || line[i] == '/')
        {
            const auto seg_text = line.substr(start, i - start);
            if (!seg_text.empty())
            {
                segments.push_back(parse_segment(seg_text));
            }
            start = i + 1;
        }
    }
    return segments;
}

std::optional<IgnoreRule> parse_ignore_line(std::string_view line)
{
    line = trim_ignore_line(line);
    if (line.empty())
    {
        return std::nullopt;
    }
    IgnoreRule rule;
    if (line.front() == '!')
    {
        rule.negated = true;
        line.remove_prefix(1);
    }
    while (!line.empty() && line.back() == '/' && !is_escaped_at(line, line.size() - 1))
    {
        rule.dir_only = true;
        line.remove_suffix(1);
    }
    if (line.empty())
    {
        return std::nullopt;
    }
    if (line.front() == '/')
    {
        rule.anchored = true;
        line.remove_prefix(1);
    }
    else if (has_unescaped_slash(line))
    {
        rule.anchored = true;
    }
    rule.segments = split_rule_segments(line);
    if (rule.segments.empty())
    {
        return std::nullopt;
    }
    return rule;
}

std::optional<fs::path> find_git_boundary(fs::path cur)
{
    for (;;)
    {
        std::error_code ec;
        const auto git_marker = fs::symlink_status(cur / ".git", ec);
        if (!ec && fs::exists(git_marker) && !fs::is_symlink(git_marker))
        {
            return cur;
        }
        if (!cur.has_relative_path())
        {
            return {};
        }
        const auto parent = cur.parent_path();
        if (parent == cur)
        {
            return {};
        }
        cur = parent;
    }
}

std::optional<std::string> read_ignore_file_contents(const IgnoreMatcher::FileLoader& loader, const fs::path& dir)
{
    if (loader)
    {
        return loader(dir);
    }
    std::error_code ec;
    const auto ignore_path = dir / ".cstyleignore";
    const auto status = fs::symlink_status(ignore_path, ec);
    if (!ec && !fs::is_symlink(status) && fs::is_regular_file(status))
    {
        return read(ignore_path);
    }
    return std::nullopt;
}

std::vector<fs::path> collect_directory_chain(const fs::path& start_dir, const fs::path& boundary)
{
    std::vector<fs::path> chain;
    const auto boundary_key = canonical_path_key(boundary);
    for (auto cur = start_dir; path_starts_with(cur, boundary); cur = cur.parent_path())
    {
        chain.push_back(cur);
        if (canonical_path_key(cur) == boundary_key || !cur.has_relative_path())
        {
            break;
        }
    }
    return chain;
}

void evaluate_dir_rules(
    const IgnoreFile& ignore_file,
    const fs::path& abs_path,
    const fs::path& dir,
    bool is_dir,
    bool& ignored
)
{
    if (ignore_file.rules.empty())
    {
        return;
    }
    const auto rel_segments = split_segments(utf8_path(abs_path.lexically_relative(dir)));
    if (rel_segments.empty())
    {
        return;
    }
    for (const auto& rule : ignore_file.rules)
    {
        if (rule_matches(rule, rel_segments, is_dir))
        {
            ignored = !rule.negated;
        }
    }
}
}
IgnoreMatcher::IgnoreMatcher(fs::path invocation_root, bool disabled, FileLoader loader) : invocation_root_(
    fs::absolute(std::move(invocation_root)).lexically_normal()
), disabled_(disabled), loader_(std::move(loader))
{
}

fs::path IgnoreMatcher::boundary_for(const fs::path& start_dir, const fs::path& extra_boundary) const
{
    const auto norm_start = fs::absolute(start_dir).lexically_normal();
    const auto within_extra = [&](const fs::path& target)
    {
        if (target.empty())
        {
            return std::optional<fs::path>{};
        }
        const auto norm = fs::absolute(target).lexically_normal();
        return path_starts_with(norm_start, norm) ? std::optional<fs::path>(norm) : std::nullopt;
    };
    if (loader_)
    {
        if (const auto extra = within_extra(extra_boundary))
        {
            return *extra;
        }
    }
    if (const auto git_root = find_git_boundary(norm_start))
    {
        return *git_root;
    }
    if (path_starts_with(norm_start, invocation_root_))
    {
        return invocation_root_;
    }
    if (const auto extra = within_extra(extra_boundary))
    {
        return *extra;
    }
    return norm_start;
}

const IgnoreFile& IgnoreMatcher::load_dir(const fs::path& dir)
{
    const auto key = canonical_path_key(dir);
    if (const auto it = cache_.find(key); it != cache_.end())
    {
        return it->second;
    }
    IgnoreFile loaded{dir, {}, false};
    if (const auto contents = read_ignore_file_contents(loader_, dir))
    {
        std::size_t pos = 0;
        while (pos < contents->size())
        {
            const auto nl = contents->find('\n', pos);
            const auto len = nl == contents->npos ? contents->size() - pos : nl - pos;
            if (auto rule = parse_ignore_line(std::string_view(*contents).substr(pos, len)))
            {
                loaded.has_negation |= rule->negated;
                loaded.rules.push_back(std::move(*rule));
            }
            pos = nl == contents->npos ? contents->size() : nl + 1;
        }
    }
    return cache_.emplace(key, std::move(loaded)).first->second;
}

bool IgnoreMatcher::has_negations_for(const fs::path& directory, const fs::path& extra_boundary)
{
    if (disabled_)
    {
        return false;
    }
    const auto dir = fs::absolute(directory).lexically_normal();
    const auto chain = collect_directory_chain(dir, boundary_for(dir, extra_boundary));
    return std::any_of(chain.begin(), chain.end(), [&](const fs::path& item)
    {
        return load_dir(item).has_negation;
    });
}

bool IgnoreMatcher::is_ignored(const fs::path& path, bool is_dir, const fs::path& extra_boundary)
{
    if (disabled_)
    {
        return false;
    }
    const auto abs = fs::absolute(path).lexically_normal();
    const auto parent = abs.has_parent_path() ? abs.parent_path() : abs;
    auto chain = collect_directory_chain(parent, boundary_for(parent, extra_boundary));
    std::reverse(chain.begin(), chain.end());
    bool ignored = false;
    for (const auto& dir : chain)
    {
        evaluate_dir_rules(load_dir(dir), abs, dir, is_dir, ignored);
    }
    return ignored;
}
}
