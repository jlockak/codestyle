#include "Files.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <iterator>
#include <mutex>
#include <optional>
#include <ostream>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace cstyle::cli
{
std::string read(std::istream& input)
{
    std::string result;
    char buffer[16384];
    while (input.read(buffer, sizeof buffer) || input.gcount() != 0)
    {
        result.append(buffer, static_cast<std::size_t>(input.gcount()));
    }
    if (input.bad() || !input.eof())
    {
        throw std::runtime_error("cannot read input");
    }
    return result;
}

std::string read(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
    {
        throw std::runtime_error("cannot open file");
    }
    return read(input);
}

bool symlink_in_path(const fs::path& path)
{
    for (auto part = fs::absolute(path); part.has_relative_path(); part = part.parent_path())
    {
        std::error_code ec;
        const auto status = fs::symlink_status(part, ec);
        if (!ec && fs::is_symlink(status))
        {
            return true;
        }
    }
    return false;
}

fs::path path_from_utf8(std::string_view value)
{
    return fs::path(std::u8string(value.begin(), value.end()));
}

std::string utf8_path(const fs::path& path)
{
    const auto u8 = path.generic_u8string();
    return std::string(u8.begin(), u8.end());
}
namespace
{
char normalize_char(char ch)
{
#ifdef _WIN32
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
#else
    return ch;
#endif
}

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

std::vector<std::string> split_segments(std::string_view text)
{
    std::vector<std::string> segments;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        while (pos < text.size() && text[pos] == '/')
        {
            ++pos;
        }
        if (pos >= text.size())
        {
            break;
        }
        const auto next = text.find('/', pos);
        const auto len = next == text.npos ? text.size() - pos : next - pos;
        const auto seg = text.substr(pos, len);
        if (seg != ".")
        {
            segments.emplace_back(seg);
        }
        pos += len;
    }
    return segments;
}

bool is_escaped_at(std::string_view text, std::size_t index)
{
    std::size_t slashes = 0;
    while (index > 0 && text[index - 1] == '\\')
    {
        ++slashes;
        --index;
    }
    return (slashes % 2) == 1;
}

IgnoreRule::Segment parse_segment(std::string_view raw)
{
    IgnoreRule::Segment segment;
    if (raw == "**")
    {
        segment.double_star = true;
        return segment;
    }
    for (std::size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] == '\\' && i + 1 < raw.size())
        {
            segment.tokens.push_back({IgnoreRule::Token::Kind::literal, raw[++i]});
        }
        else if (raw[i] == '*')
        {
            // Collapse consecutive '*' (including '**' inside a non-standalone segment).
            if (segment.tokens.empty() || segment.tokens.back().kind != IgnoreRule::Token::Kind::star)
            {
                segment.tokens.push_back({IgnoreRule::Token::Kind::star, '*'});
            }
        }
        else if (raw[i] == '?')
        {
            segment.tokens.push_back({IgnoreRule::Token::Kind::question, '?'});
        }
        else
        {
            segment.tokens.push_back({IgnoreRule::Token::Kind::literal, raw[i]});
        }
    }
    return segment;
}

bool match_segment(const std::vector<IgnoreRule::Token>& tokens, std::string_view text)
{
    std::size_t ti = 0;
    std::size_t si = 0;
    std::size_t star_idx = tokens.size();
    std::size_t match_si = 0;
    while (si < text.size())
    {
        if (ti < tokens.size() && (tokens[ti].kind == IgnoreRule::Token::Kind::question || (tokens[ti].kind
            == IgnoreRule::Token::Kind::literal && normalize_char(tokens[ti].ch) == normalize_char(text[si]))))
        {
            ++ti;
            ++si;
        }
        else if (ti < tokens.size() && tokens[ti].kind == IgnoreRule::Token::Kind::star)
        {
            star_idx = ti++;
            match_si = si;
        }
        else if (star_idx < tokens.size())
        {
            ti = star_idx + 1;
            si = ++match_si;
        }
        else
        {
            return false;
        }
    }
    while (ti < tokens.size() && tokens[ti].kind == IgnoreRule::Token::Kind::star)
    {
        ++ti;
    }
    return ti == tokens.size();
}

bool match_segments_rec(
    const std::vector<IgnoreRule::Segment>& pat,
    std::size_t pi,
    const std::vector<std::string>& target,
    std::size_t ti,
    std::size_t t_end
)
{
    while (pi < pat.size())
    {
        if (pat[pi].double_star)
        {
            while (pi + 1 < pat.size() && pat[pi + 1].double_star)
            {
                ++pi;
            }
            if (pi + 1 == pat.size())
            {
                return true;
            }
            for (std::size_t k = ti; k <= t_end; ++k)
            {
                if (match_segments_rec(pat, pi + 1, target, k, t_end))
                {
                    return true;
                }
            }
            return false;
        }
        if (ti >= t_end || !match_segment(pat[pi].tokens, target[ti]))
        {
            return false;
        }
        ++pi;
        ++ti;
    }
    return ti == t_end;
}

bool rule_matches(const IgnoreRule& rule, const std::vector<std::string>& rel_segments, bool is_dir)
{
    if (rel_segments.empty() || rule.segments.empty())
    {
        return false;
    }
    for (std::size_t prefix_len = 1; prefix_len <= rel_segments.size(); ++prefix_len)
    {
        const bool prefix_is_dir = (prefix_len < rel_segments.size()) || is_dir;
        if (rule.dir_only && !prefix_is_dir)
        {
            continue;
        }
        if (rule.anchored)
        {
            if (match_segments_rec(rule.segments, 0, rel_segments, 0, prefix_len))
            {
                return true;
            }
        }
        else if (rule.segments.size() == 1)
        {
            if (rule.segments[0].double_star || match_segment(rule.segments[0].tokens, rel_segments[prefix_len - 1]))
            {
                return true;
            }
        }
    }
    return false;
}

std::optional<IgnoreRule> parse_ignore_line(std::string_view line)
{
    while (!line.empty() && line.back() == '\r')
    {
        line.remove_suffix(1);
    }
    while (!line.empty() && (line.back() == ' ' || line.back() == '\t') && !is_escaped_at(line, line.size() - 1))
    {
        line.remove_suffix(1);
    }
    if (line.empty())
    {
        return std::nullopt;
    }
    bool only_space = true;
    for (const char ch : line)
    {
        if (ch != ' ' && ch != '\t')
        {
            only_space = false;
            break;
        }
    }
    if (only_space || line.front() == '#')
    {
        return std::nullopt;
    }
    IgnoreRule rule;
    if (line.front() == '!')
    {
        rule.negated = true;
        line.remove_prefix(1);
    }
    if (line.empty())
    {
        return std::nullopt;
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
    for (std::size_t i = 0; i < line.size(); ++i)
    {
        if (line[i] == '\\' && i + 1 < line.size())
        {
            ++i;
        }
        else if (line[i] == '/')
        {
            rule.anchored = true;
            break;
        }
    }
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
                rule.segments.push_back(parse_segment(seg_text));
            }
            start = i + 1;
        }
    }
    if (rule.segments.empty())
    {
        return std::nullopt;
    }
    return rule;
}
}
std::string canonical_path_key(const fs::path& path)
{
    auto normalized = utf8_path(fs::absolute(path).lexically_normal());
#ifdef _WIN32
    for (char& ch : normalized)
    {
        ch = normalize_char(ch);
    } 
#endif
    return normalized;
}

IgnoreMatcher::IgnoreMatcher(fs::path invocation_root, bool disabled, FileLoader loader) : invocation_root_(
    fs::absolute(std::move(invocation_root)).lexically_normal()
), disabled_(disabled), loader_(std::move(loader))
{
}

fs::path IgnoreMatcher::boundary_for(const fs::path& start_dir, const fs::path& extra_boundary) const
{
    if (!extra_boundary.empty() && loader_)
    {
        const auto norm_extra = fs::absolute(extra_boundary).lexically_normal();
        const auto norm_start = fs::absolute(start_dir).lexically_normal();
        if (path_starts_with(norm_start, norm_extra))
        {
            return norm_extra;
        }
    }
    auto cur = fs::absolute(start_dir).lexically_normal();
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
            break;
        }
        const auto parent = cur.parent_path();
        if (parent == cur)
        {
            break;
        }
        cur = parent;
    }
    const auto norm_start = fs::absolute(start_dir).lexically_normal();
    if (path_starts_with(norm_start, invocation_root_))
    {
        return invocation_root_;
    }
    if (!extra_boundary.empty())
    {
        const auto norm_extra = fs::absolute(extra_boundary).lexically_normal();
        if (path_starts_with(norm_start, norm_extra))
        {
            return norm_extra;
        }
    }
    return norm_start;
}

const IgnoreFile& IgnoreMatcher::load_dir(const fs::path& dir)
{
    const auto key = canonical_path_key(dir);
    auto it = cache_.find(key);
    if (it != cache_.end())
    {
        return it->second;
    }
    IgnoreFile loaded{dir, {}, false};
    std::optional<std::string> contents;
    if (loader_)
    {
        contents = loader_(dir);
    }
    else
    {
        std::error_code ec;
        const auto ignore_path = dir / ".cstyleignore";
        const auto status = fs::symlink_status(ignore_path, ec);
        if (!ec && !fs::is_symlink(status) && fs::is_regular_file(status))
        {
            contents = read(ignore_path);
        }
    }
    if (contents)
    {
        std::size_t pos = 0;
        while (pos < contents->size())
        {
            const auto nl = contents->find('\n', pos);
            const auto len = nl == contents->npos ? contents->size() - pos : nl - pos;
            if (auto rule = parse_ignore_line(std::string_view(*contents).substr(pos, len)))
            {
                if (rule->negated)
                {
                    loaded.has_negation = true;
                }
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
    const auto boundary = boundary_for(dir, extra_boundary);
    std::vector<fs::path> chain;
    for (auto cur = dir; path_starts_with(cur, boundary); cur = cur.parent_path())
    {
        chain.push_back(cur);
        if (canonical_path_key(cur) == canonical_path_key(boundary) || !cur.has_relative_path())
        {
            break;
        }
    }
    for (const auto& item : chain)
    {
        if (load_dir(item).has_negation)
        {
            return true;
        }
    }
    return false;
}

bool IgnoreMatcher::is_ignored(const fs::path& path, bool is_dir, const fs::path& extra_boundary)
{
    if (disabled_)
    {
        return false;
    }
    const auto abs = fs::absolute(path).lexically_normal();
    const auto parent = abs.has_parent_path() ? abs.parent_path() : abs;
    const auto boundary = boundary_for(parent, extra_boundary);
    std::vector<fs::path> chain;
    for (auto cur = parent; path_starts_with(cur, boundary); cur = cur.parent_path())
    {
        chain.push_back(cur);
        if (canonical_path_key(cur) == canonical_path_key(boundary) || !cur.has_relative_path())
        {
            break;
        }
    }
    std::reverse(chain.begin(), chain.end());
    bool ignored = false;
    for (const auto& dir : chain)
    {
        const auto& ignore_file = load_dir(dir);
        if (ignore_file.rules.empty())
        {
            continue;
        }
        const auto rel = abs.lexically_relative(dir);
        const auto rel_segments = split_segments(utf8_path(rel));
        if (rel_segments.empty())
        {
            continue;
        }
        for (const auto& rule : ignore_file.rules)
        {
            if (rule_matches(rule, rel_segments, is_dir))
            {
                ignored = !rule.negated;
            }
        }
    }
    return ignored;
}

SelectionReport collect_paths(
    const std::vector<fs::path>& inputs,
    bool recursive,
    bool no_ignore,
    bool(* include_file)(const fs::path& path, bool explicit_path),
    std::ostream& errors
)
{
    SelectionReport report;
    IgnoreMatcher matcher(fs::current_path(), no_ignore);
    std::map<std::string, SelectedPath> unique_selected;
    std::map<std::string, fs::path> unique_ignored;
    std::map<std::string, fs::path> unique_discovered;
    const auto record_file = [&](const fs::path& candidate, bool explicit_path, const fs::path& root_boundary)
    {
        if (include_file && !include_file(candidate, explicit_path))
        {
            return;
        }
        const auto key = canonical_path_key(candidate);
        unique_discovered.try_emplace(key, candidate);
        if (matcher.is_ignored(candidate, false, root_boundary))
        {
            if (unique_selected.find(key) == unique_selected.end())
            {
                unique_ignored.try_emplace(key, candidate);
            }
            return;
        }
        auto existing = unique_selected.find(key);
        if (existing == unique_selected.end())
        {
            unique_selected.emplace(key, SelectedPath{candidate, explicit_path});
        }
        else
        {
            existing->second.explicit_path |= explicit_path;
        }
        unique_ignored.erase(key);
    };
    const auto walk_dir = [&](auto& self, const fs::path& dir, const fs::path& root_boundary)->void
    {
        std::error_code ec;
        fs::directory_iterator it(dir, ec);
        if (ec)
        {
            errors << utf8_path(dir) << ": " << ec.message() << '\n';
            report.errors.push_back({dir, ec.message()});
            report.failed = true;
            return;
        }
        std::vector<std::pair<std::string, fs::directory_entry>> entries;
        for (; it != fs::directory_iterator{}; it.increment(ec))
        {
            if (ec)
            {
                errors << utf8_path(dir) << ": " << ec.message() << '\n';
                report.errors.push_back({dir, ec.message()});
                report.failed = true;
                break;
            }
            entries.emplace_back(canonical_path_key(it->path()), *it);
        }
        std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b)
        {
            return a.first < b.first;
        });
        for (const auto& [key, entry] : entries)
        {
            (void) key;
            const auto st = entry.symlink_status(ec);
            if (ec)
            {
                errors << utf8_path(entry.path()) << ": " << ec.message() << '\n';
                report.errors.push_back({entry.path(), ec.message()});
                report.failed = true;
                continue;
            }
            if (fs::is_symlink(st))
            {
                continue;
            }
            if (fs::is_directory(st))
            {
                if (entry.path().filename() == ".git")
                {
                    continue;
                }
                if (!matcher.has_negations_for(entry.path(), root_boundary)
                    && matcher.is_ignored(entry.path(), true, root_boundary))
                {
                    continue;
                }
                self(self, entry.path(), root_boundary);
            }
            else if (fs::is_regular_file(st))
            {
                record_file(entry.path(), false, root_boundary);
            }
        }
    };
    for (const auto& input : inputs)
    {
        try
        {
            if (symlink_in_path(input))
            {
                throw std::runtime_error("symbolic links are skipped");
            }
            const auto st = fs::symlink_status(input);
            if (fs::is_regular_file(st))
            {
                record_file(input, true, {});
            }
            else if (fs::is_directory(st))
            {
                if (!recursive)
                {
                    throw std::runtime_error("directory requires --recursive");
                }
                walk_dir(walk_dir, input, fs::absolute(input).lexically_normal());
            }
            else
            {
                throw std::runtime_error("expected an existing regular file or directory");
            }
        }
        catch (const std::exception& error)
        {
            errors << utf8_path(input) << ": " << error.what() << '\n';
            report.errors.push_back({input, error.what()});
            report.failed = true;
        }
    }
    report.discovered_count = unique_discovered.size();
    for (auto& [key, item] : unique_selected)
    {
        report.selected.push_back(std::move(item));
    }
    for (auto& [key, path] : unique_ignored)
    {
        report.ignored.push_back(std::move(path));
    }
    return report;
}
namespace
{

#ifdef _WIN32
using Handle = HANDLE;
const Handle invalid_handle = INVALID_HANDLE_VALUE;
Handle open_temp(const fs::path& path)
{
    return CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
}

bool close_temp(Handle handle)
{
    return CloseHandle(handle) != 0;
}
#else
using Handle = int;
constexpr Handle invalid_handle = -1;
Handle open_temp(const fs::path& path)
{
    return ::open(path.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
}

bool close_temp(Handle handle)
{
    return ::close(handle) == 0;
}
#endif

struct Temp
{
    fs::path path;
    Handle handle = invalid_handle;
    bool owned = false;
    ~Temp()
    {
        if (handle != invalid_handle)
        {
            close_temp(handle);
        }
        if (owned)
        {
            std::error_code ignored;
            fs::remove(path, ignored);
        }
    }
};
bool write_temp(Handle handle, std::string_view bytes, fs::perms permissions)
{
    while (!bytes.empty())
    {
        const auto count = std::min<std::size_t>(bytes.size(), 1'048'576);
#ifdef _WIN32
        DWORD written = 0;
        if (!WriteFile(handle, bytes.data(), static_cast<DWORD>(count), &written, nullptr))
        {
            return false;
        } 
#else
        const auto written = ::write(handle, bytes.data(), count);
        if (written < 0 && errno == EINTR)
        {
            continue;
        } 
#endif
        if (written <= 0)
        {
            return false;
        }
        bytes.remove_prefix(static_cast<std::size_t>(written));
    }
#ifdef _WIN32
    (void) permissions;
    return FlushFileBuffers(handle) != 0;
#else
    return ::fchmod(handle, static_cast<mode_t>(permissions)) == 0 && ::fsync(handle) == 0;
#endif
}

std::vector<std::string_view> lines(std::string_view bytes)
{
    std::vector<std::string_view> result;
    while (!bytes.empty())
    {
        const auto newline = bytes.find('\n');
        const auto count = newline == bytes.npos ? bytes.size() : newline + 1;
        result.push_back(bytes.substr(0, count));
        bytes.remove_prefix(count);
    }
    return result;
}

void line(std::ostream& out, char marker, std::string_view bytes)
{
    out << marker << bytes;
    if (!bytes.ends_with('\n'))
    {
        out << "\n\\ No newline at end of file\n";
    }
}
}
void replace(const fs::path& path, std::string_view original, std::string_view formatted, fs::file_time_type timestamp)
{
    const auto perms = fs::status(path).permissions();
    const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    if ((perms & writable) == fs::perms::none)
    {
        throw std::runtime_error("file is read-only");
    }
    Temp temp;
    static std::atomic<std::uint64_t> temp_counter{0};
    const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
    const auto seq = temp_counter.fetch_add(1, std::memory_order_relaxed);
    for (unsigned attempt = 0; attempt < 32 && !temp.owned; ++attempt)
    {
        temp.path = path.parent_path() / (".cstyle-" + std::to_string(time) + "-" + std::to_string(seq) + "-"
            + std::to_string(attempt) + ".tmp");
        temp.handle = open_temp(temp.path);
        temp.owned = temp.handle != invalid_handle;
    }
    if (!temp.owned)
    {
        throw std::runtime_error("cannot create sibling temporary file");
    }
    if (!write_temp(temp.handle, formatted, perms))
    {
        throw std::runtime_error("cannot write sibling temporary file");
    }
    const auto closed = close_temp(temp.handle);
    temp.handle = invalid_handle;
    if (!closed)
    {
        throw std::runtime_error("cannot close sibling temporary file");
    }
    if (symlink_in_path(path) || !fs::is_regular_file(path) || fs::last_write_time(path) != timestamp || read(path)
        != original || fs::last_write_time(path) != timestamp || fs::status(path).permissions() != perms)
    {
        throw std::runtime_error("source changed before replacement");
    } 
#ifdef _WIN32
    static std::mutex win_replace_mutex;
    std::lock_guard<std::mutex> replace_lock(win_replace_mutex);
    DWORD replace_err = 0;
    bool replaced = false;
    for (int retry = 0; retry < 10; ++retry)
    {
        if (ReplaceFileW(path.c_str(), temp.path.c_str(), nullptr, 0, nullptr, nullptr))
        {
            replaced = true;
            break;
        }
        replace_err = GetLastError();
        if (replace_err != ERROR_SHARING_VIOLATION && replace_err != ERROR_LOCK_VIOLATION && replace_err
            != ERROR_UNABLE_TO_REMOVE_REPLACED && replace_err != ERROR_UNABLE_TO_MOVE_REPLACEMENT && replace_err
            != ERROR_UNABLE_TO_MOVE_REPLACEMENT_2)
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    if (!replaced)
    {
        throw std::runtime_error("cannot replace original file (" + std::to_string(replace_err) + ")");
    } 
#else
    fs::rename(temp.path, path);
#endif
    temp.owned = false;
}

void diff(std::ostream& out, std::string_view label, std::string_view before, std::string_view after)
{
    const auto old_lines = lines(before);
    const auto new_lines = lines(after);
    std::size_t prefix = 0;
    while (prefix < old_lines.size() && prefix < new_lines.size() && old_lines[prefix] == new_lines[prefix])
    {
        ++prefix;
    }
    std::size_t suffix = 0;
    while (suffix < old_lines.size() - prefix && suffix < new_lines.size() - prefix && old_lines[old_lines.size() - 1
        - suffix] == new_lines[new_lines.size() - 1 - suffix])
    {
        ++suffix;
    }
    const auto begin = prefix > 3 ? prefix - 3 : 0;
    const auto context = std::min<std::size_t>(3, suffix);
    const auto old_end = old_lines.size() - suffix;
    const auto new_end = new_lines.size() - suffix;
    const auto old_count = old_end + context - begin;
    const auto new_count = new_end + context - begin;
    out << "--- a/" << label << "\n+++ b/" << label << '\n' << "@@ -" << begin + (old_count != 0) << ',' << old_count
        << " +" << begin + (new_count != 0) << ',' << new_count << " @@\n";
    for (auto i = begin; i < prefix; ++i)
    {
        line(out, ' ', old_lines[i]);
    }
    for (auto i = prefix; i < old_end; ++i)
    {
        line(out, '-', old_lines[i]);
    }
    for (auto i = prefix; i < new_end; ++i)
    {
        line(out, '+', new_lines[i]);
    }
    for (auto i = old_end; i < old_end + context; ++i)
    {
        line(out, ' ', old_lines[i]);
    }
}
}
