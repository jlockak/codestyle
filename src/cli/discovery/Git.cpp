#include "cli/discovery/Git.h"

#include <algorithm>
#include <array>
#include <map>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <utility>

namespace cstyle::cli
{
namespace
{
std::string trim_line(std::string value)
{
    while (!value.empty() && (value.back() == '\n' || value.back() == '\r'))
    {
        value.pop_back();
    }
    return value;
}

std::vector<std::string_view> split_nul(std::string_view data)
{
    std::vector<std::string_view> fields;
    std::size_t pos = 0;
    while (pos < data.size())
    {
        const auto next = data.find('\0', pos);
        if (next == data.npos)
        {
            fields.push_back(data.substr(pos));
            break;
        }
        fields.push_back(data.substr(pos, next - pos));
        pos = next + 1;
    }
    return fields;
}

std::string repo_rel_dir(const fs::path& repo_root, const fs::path& dir)
{
    const auto rel = fs::absolute(dir).lexically_normal().lexically_relative(repo_root);
    auto u8 = utf8_path(rel);
    if (u8 == ".")
    {
        return {};
    }
    while (!u8.empty() && u8.back() == '/')
    {
        u8.pop_back();
    }
    return u8;
}

bool resolve_repo_root(GitSelection& selection, std::ostream& errors)
{
    const auto top_res = run_git({"-C", utf8_path(fs::current_path()), "rev-parse", "--show-toplevel"});
    if (top_res.not_found)
    {
        errors << "git executable not found\n";
        selection.errors.push_back({{}, "git executable not found"});
        selection.failed = true;
        return false;
    }
    if (top_res.exit_code != 0)
    {
        errors << "not inside a git repository\n";
        selection.errors.push_back({{}, "not inside a git repository"});
        selection.failed = true;
        return false;
    }
    const auto top_str = trim_line(top_res.stdout_bytes);
    selection.repo_root = fs::absolute(path_from_utf8(top_str)).lexically_normal();
    return true;
}

std::optional<std::string> resolve_base_tree(const std::string& top, std::ostream& errors)
{
    const auto head_res = run_git({"-C", top, "rev-parse", "--verify", "HEAD"});
    if (head_res.exit_code == 0)
    {
        return std::string("HEAD");
    }
    const auto empty_res = run_git({"-C", top, "hash-object", "-t", "tree", "--stdin"});
    if (empty_res.exit_code != 0)
    {
        errors << "cannot determine repository base tree\n";
        return {};
    }
    return trim_line(empty_res.stdout_bytes);
}

bool collect_unmerged_conflicts(
    const std::string& top,
    std::set<std::string>& conflicted,
    GitSelection& selection,
    std::ostream& errors
)
{
    const auto unmerged_res = run_git({"-C", top, "ls-files", "--unmerged", "-z"});
    if (unmerged_res.exit_code != 0)
    {
        errors << "git ls-files failed: " << trim_line(unmerged_res.stderr_bytes) << '\n';
        selection.failed = true;
        return false;
    }
    for (const auto field : split_nul(unmerged_res.stdout_bytes))
    {
        const auto tab = field.find('\t');
        if (tab == field.npos)
        {
            continue;
        }
        const auto path_str = std::string(field.substr(tab + 1));
        if (conflicted.insert(path_str).second)
        {
            errors << path_str << ": unresolved merge conflict\n";
            selection.errors.push_back({path_from_utf8(path_str), "unresolved merge conflict"});
            selection.failed = true;
        }
    }
    return true;
}

std::vector<std::string> build_diff_args(
    const std::string& top,
    bool staged,
    std::string_view mode_flag,
    const std::string& base_tree
)
{
    std::vector<std::string> args = {"-C", top, "diff"};
    if (staged)
    {
        args.emplace_back("--cached");
    }
    args.emplace_back(mode_flag);
    args.emplace_back("-z");
    args.emplace_back("-M");
    args.push_back(base_tree);
    return args;
}

std::set<std::string> collect_binary_paths(const std::string& top, bool staged, const std::string& base_tree)
{
    std::set<std::string> binary_paths;
    const auto numstat_res = run_git(build_diff_args(top, staged, "--numstat", base_tree));
    if (numstat_res.exit_code != 0)
    {
        return binary_paths;
    }
    const auto fields = split_nul(numstat_res.stdout_bytes);
    for (std::size_t i = 0; i < fields.size(); ++i)
    {
        const auto entry = fields[i];
        const auto tab1 = entry.find('\t');
        const auto tab2 = tab1 == entry.npos ? entry.npos : entry.find('\t', tab1 + 1);
        if (tab2 == entry.npos)
        {
            continue;
        }
        const auto added = entry.substr(0, tab1);
        const auto deleted = entry.substr(tab1 + 1, tab2 - (tab1 + 1));
        std::string_view target = entry.substr(tab2 + 1);
        if (target.empty() && i + 2 < fields.size())
        {
            target = fields[i + 2];
            i += 2;
        }
        if (added == "-" && deleted == "-" && !target.empty())
        {
            binary_paths.emplace(target);
        }
    }
    return binary_paths;
}
struct RawDiffEntry
{
    std::string_view new_mode;
    std::string_view status;
    std::string_view target;
};
std::optional<RawDiffEntry> parse_raw_diff_entry(
    const std::vector<std::string_view>& raw_fields,
    std::size_t& i,
    bool& eof
)
{
    const auto header = raw_fields[i];
    const auto path1 = raw_fields[i + 1];
    i += 2;
    if (!header.starts_with(':'))
    {
        return {};
    }
    const auto s1 = header.find(' ');
    const auto s2 = s1 == header.npos ? header.npos : header.find(' ', s1 + 1);
    const auto s3 = s2 == header.npos ? header.npos : header.find(' ', s2 + 1);
    const auto s4 = s3 == header.npos ? header.npos : header.find(' ', s3 + 1);
    if (s4 == header.npos)
    {
        return {};
    }
    const auto new_mode = header.substr(s1 + 1, s2 - (s1 + 1));
    const auto status = header.substr(s4 + 1);
    std::string_view target = path1;
    if (!status.empty() && (status[0] == 'R' || status[0] == 'C'))
    {
        if (i >= raw_fields.size())
        {
            eof = true;
            return {};
        }
        target = raw_fields[i++];
    }
    return RawDiffEntry{new_mode, status, target};
}

bool is_eligible_working_file(const fs::path& abs_path)
{
    if (symlink_in_path(abs_path))
    {
        return false;
    }
    std::error_code ec;
    const auto st = fs::symlink_status(abs_path, ec);
    return !ec && !fs::is_symlink(st) && fs::is_regular_file(st);
}

bool is_selectable_entry(const RawDiffEntry& entry)
{
    if (entry.status.empty() || entry.status[0] == 'D' || entry.status[0] == 'U')
    {
        return false;
    }
    return entry.new_mode != "000000" && entry.new_mode != "120000" && entry.new_mode != "160000";
}
struct GitDiffFilter
{
    const fs::path& repo_root;
    bool staged;
    bool(* include_file)(const fs::path& path, bool explicit_path);
    const std::set<std::string>& conflicted;
    const std::set<std::string>& binary_paths;
    IgnoreMatcher & matcher;
};

struct GitCollectedSets
{
    std::map<std::string, GitInput> unique_selected;
    std::map<std::string, fs::path> unique_ignored;
    std::map<std::string, fs::path> unique_discovered;
};
bool should_include_git_target(
    const GitDiffFilter& filter,
    const RawDiffEntry& entry,
    const std::string& target_str,
    const fs::path& abs_path
)
{
    if (!is_selectable_entry(entry) || filter.conflicted.count(target_str) || filter.binary_paths.count(target_str))
    {
        return false;
    }
    if (filter.include_file && !filter.include_file(abs_path, false))
    {
        return false;
    }
    return filter.staged || is_eligible_working_file(abs_path);
}

void record_git_entry(const GitDiffFilter& filter, GitCollectedSets& collected, const RawDiffEntry& entry)
{
    const std::string target_str(entry.target);
    const auto abs_path = (filter.repo_root / path_from_utf8(target_str)).lexically_normal();
    if (!should_include_git_target(filter, entry, target_str, abs_path))
    {
        return;
    }
    const auto key = canonical_path_key(abs_path);
    collected.unique_discovered.try_emplace(key, abs_path);
    if (filter.matcher.is_ignored(abs_path, false, filter.repo_root))
    {
        if (collected.unique_selected.find(key) == collected.unique_selected.end())
        {
            collected.unique_ignored.try_emplace(key, abs_path);
        }
        return;
    }
    std::optional<std::string> blob;
    if (filter.staged)
    {
        blob = read_git_index_blob(filter.repo_root, target_str);
        if (!blob)
        {
            return;
        }
    }
    collected.unique_selected.try_emplace(key, GitInput{filter.repo_root, target_str, abs_path, std::move(blob)});
}

IgnoreMatcher make_git_matcher(const fs::path& repo_root, bool staged, bool no_ignore)
{
    IgnoreMatcher::FileLoader index_ignore_loader;
    if (staged)
    {
        index_ignore_loader = [repo_root](const fs::path& dir)->std::optional<std::string>
        {
            const auto rel_dir = repo_rel_dir(repo_root, dir);
            const std::string ignore_rel = rel_dir.empty() ? ".cstyleignore" : rel_dir + "/.cstyleignore";
            return read_git_index_blob(repo_root, ignore_rel);
        };
    }
    return IgnoreMatcher(fs::current_path(), no_ignore, std::move(index_ignore_loader));
}

void finalize_git_selection(GitCollectedSets& collected, GitSelection& selection)
{
    selection.discovered_count = collected.unique_discovered.size();
    for (auto& [key, item] : collected.unique_selected)
    {
        selection.selected.push_back(std::move(item));
    }
    for (auto& [key, path] : collected.unique_ignored)
    {
        selection.ignored.push_back(std::move(path));
    }
}
}
std::optional<std::string> read_git_index_blob(const fs::path& repo_root, std::string_view repo_rel_path)
{
    const auto top = utf8_path(repo_root);
    // Verify it is a regular blob in the index (mode 100644/100755, not symlink 120000 or submodule 160000).
    const auto stage = run_git({"-C", top, "ls-files", "--stage", "-z", "--", std::string(repo_rel_path)});
    if (stage.exit_code != 0 || stage.stdout_bytes.empty())
    {
        return std::nullopt;
    }
    const auto tab = stage.stdout_bytes.find('\t');
    const auto space = stage.stdout_bytes.find(' ');
    if (tab == std::string::npos || space == std::string::npos)
    {
        return std::nullopt;
    }
    const std::string_view mode(stage.stdout_bytes.data(), space);
    if (mode != "100644" && mode != "100755")
    {
        return std::nullopt;
    }
    const auto blob = run_git({"-C", top, "cat-file", "blob", ":" + std::string(repo_rel_path)});
    if (blob.exit_code != 0)
    {
        return std::nullopt;
    }
    return blob.stdout_bytes;
}

GitSelection collect_git_paths(
    bool staged,
    bool no_ignore,
    bool(* include_file)(const fs::path& path, bool explicit_path),
    std::ostream& errors
)
{
    GitSelection selection;
    if (!resolve_repo_root(selection, errors))
    {
        return selection;
    }
    const auto top = utf8_path(selection.repo_root);
    const auto base_tree = resolve_base_tree(top, errors);
    if (!base_tree)
    {
        selection.failed = true;
        return selection;
    }
    std::set<std::string> conflicted;
    if (!collect_unmerged_conflicts(top, conflicted, selection, errors))
    {
        return selection;
    }
    const auto binary_paths = collect_binary_paths(top, staged, *base_tree);
    const auto raw_res = run_git(build_diff_args(top, staged, "--raw", *base_tree));
    if (raw_res.exit_code != 0)
    {
        errors << "git diff failed: " << trim_line(raw_res.stderr_bytes) << '\n';
        selection.failed = true;
        return selection;
    }
    auto matcher = make_git_matcher(selection.repo_root, staged, no_ignore);
    const GitDiffFilter filter{selection.repo_root, staged, include_file, conflicted, binary_paths, matcher};
    GitCollectedSets collected;
    const auto raw_fields = split_nul(raw_res.stdout_bytes);
    bool eof = false;
    for (std::size_t i = 0; i + 1 < raw_fields.size() && !eof;)
    {
        if (const auto entry = parse_raw_diff_entry(raw_fields, i, eof))
        {
            record_git_entry(filter, collected, *entry);
        }
    }
    finalize_git_selection(collected, selection);
    return selection;
}
}
