#include "cli/discovery/Files.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <fstream>
#include <mutex>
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

std::string canonical_path_key(const fs::path& path)
{
    auto normalized = utf8_path(fs::absolute(path).lexically_normal());
#ifdef _WIN32
    for (char& ch : normalized)
    {
        ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    }
#endif
    return normalized;
}
namespace
{
struct WalkPolicy
{
    bool recursive;
    bool(* include_file)(const fs::path& path, bool explicit_path);
    std::ostream& errors;
    IgnoreMatcher matcher;
};

struct CollectedPaths
{
    SelectionReport report;
    std::map<std::string, SelectedPath> unique_selected;
    std::map<std::string, fs::path> unique_ignored;
    std::map<std::string, fs::path> unique_discovered;
};
void record_walk_error(
    CollectedPaths& collected,
    std::ostream& errors,
    const fs::path& path,
    const std::string& message
)
{
    errors << utf8_path(path) << ": " << message << '\n';
    collected.report.errors.push_back({path, message});
    collected.report.failed = true;
}

void record_walk_file(
    WalkPolicy& policy,
    CollectedPaths& collected,
    const fs::path& candidate,
    bool explicit_path,
    const fs::path& root_boundary
)
{
    if (policy.include_file && !policy.include_file(candidate, explicit_path))
    {
        return;
    }
    const auto key = canonical_path_key(candidate);
    collected.unique_discovered.try_emplace(key, candidate);
    if (policy.matcher.is_ignored(candidate, false, root_boundary))
    {
        if (collected.unique_selected.find(key) == collected.unique_selected.end())
        {
            collected.unique_ignored.try_emplace(key, candidate);
        }
        return;
    }
    auto existing = collected.unique_selected.find(key);
    if (existing == collected.unique_selected.end())
    {
        collected.unique_selected.emplace(key, SelectedPath{candidate, explicit_path});
    }
    else
    {
        existing->second.explicit_path |= explicit_path;
    }
    collected.unique_ignored.erase(key);
}

std::vector<std::pair<std::string, fs::directory_entry>> sorted_walk_entries(
    CollectedPaths& collected,
    std::ostream& errors,
    const fs::path& dir,
    bool& ok
)
{
    std::vector<std::pair<std::string, fs::directory_entry>> entries;
    std::error_code ec;
    fs::directory_iterator it(dir, ec);
    if (ec)
    {
        record_walk_error(collected, errors, dir, ec.message());
        ok = false;
        return entries;
    }
    for (; it != fs::directory_iterator{}; it.increment(ec))
    {
        if (ec)
        {
            record_walk_error(collected, errors, dir, ec.message());
            break;
        }
        entries.emplace_back(canonical_path_key(it->path()), *it);
    }
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b)
    {
        return a.first < b.first;
    });
    ok = true;
    return entries;
}

void walk_dir(WalkPolicy& policy, CollectedPaths& collected, const fs::path& dir, const fs::path& root_boundary)
{
    bool ok = false;
    const auto entries = sorted_walk_entries(collected, policy.errors, dir, ok);
    if (!ok)
    {
        return;
    }
    for (const auto& [key, entry] : entries)
    {
        (void) key;
        std::error_code ec;
        const auto st = entry.symlink_status(ec);
        if (ec)
        {
            record_walk_error(collected, policy.errors, entry.path(), ec.message());
            continue;
        }
        if (fs::is_symlink(st))
        {
            continue;
        }
        if (fs::is_directory(st))
        {
            const bool descend = entry.path().filename() != ".git"
                && (policy.matcher.has_negations_for(entry.path(), root_boundary)
                || !policy.matcher.is_ignored(entry.path(), true, root_boundary));
            if (descend)
            {
                walk_dir(policy, collected, entry.path(), root_boundary);
            }
        }
        else if (fs::is_regular_file(st))
        {
            record_walk_file(policy, collected, entry.path(), false, root_boundary);
        }
    }
}

void add_walk_input(WalkPolicy& policy, CollectedPaths& collected, const fs::path& input)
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
            record_walk_file(policy, collected, input, true, {});
            return;
        }
        if (!fs::is_directory(st))
        {
            throw std::runtime_error("expected an existing regular file or directory");
        }
        if (!policy.recursive)
        {
            throw std::runtime_error("directory requires --recursive");
        }
        walk_dir(policy, collected, input, fs::absolute(input).lexically_normal());
    }
    catch (const std::exception& error)
    {
        record_walk_error(collected, policy.errors, input, error.what());
    }
}

SelectionReport finalize_walk_report(CollectedPaths& collected)
{
    collected.report.discovered_count = collected.unique_discovered.size();
    for (auto& [key, item] : collected.unique_selected)
    {
        collected.report.selected.push_back(std::move(item));
    }
    for (auto& [key, path] : collected.unique_ignored)
    {
        collected.report.ignored.push_back(std::move(path));
    }
    return std::move(collected.report);
}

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

Temp create_sibling_temp(const fs::path& path)
{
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
    return temp;
}

void verify_unchanged_source(
    const fs::path& path,
    std::string_view original,
    fs::file_time_type timestamp,
    fs::perms perms
)
{
    const bool valid = !symlink_in_path(path) && fs::is_regular_file(path) && fs::last_write_time(path) == timestamp
        && read(path) == original && fs::last_write_time(path) == timestamp && fs::status(path).permissions() == perms;
    if (!valid)
    {
        throw std::runtime_error("source changed before replacement");
    }
}

#ifdef _WIN32
bool is_retryable_replace_error(DWORD err)
{
    return err == ERROR_SHARING_VIOLATION || err == ERROR_LOCK_VIOLATION || err == ERROR_UNABLE_TO_REMOVE_REPLACED
        || err == ERROR_UNABLE_TO_MOVE_REPLACEMENT || err == ERROR_UNABLE_TO_MOVE_REPLACEMENT_2;
}
#endif

void commit_replace(const fs::path& temp_path, const fs::path& target_path)
{
#ifdef _WIN32
    static std::mutex win_replace_mutex;
    std::lock_guard<std::mutex> replace_lock(win_replace_mutex);
    DWORD replace_err = 0;
    for (int retry = 0; retry < 10; ++retry)
    {
        if (ReplaceFileW(target_path.c_str(), temp_path.c_str(), nullptr, 0, nullptr, nullptr))
        {
            return;
        }
        replace_err = GetLastError();
        if (!is_retryable_replace_error(replace_err))
        {
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    throw std::runtime_error("cannot replace original file (" + std::to_string(replace_err) + ")");
#else
    fs::rename(temp_path, target_path);
#endif
}
}
SelectionReport collect_paths(
    const std::vector<fs::path>& inputs,
    bool recursive,
    bool no_ignore,
    bool(* include_file)(const fs::path& path, bool explicit_path),
    std::ostream& errors
)
{
    WalkPolicy policy{recursive, include_file, errors, IgnoreMatcher(fs::current_path(), no_ignore)};
    CollectedPaths collected;
    for (const auto& input : inputs)
    {
        add_walk_input(policy, collected, input);
    }
    return finalize_walk_report(collected);
}

void replace(const fs::path& path, std::string_view original, std::string_view formatted, fs::file_time_type timestamp)
{
    const auto perms = fs::status(path).permissions();
    const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    if ((perms & writable) == fs::perms::none)
    {
        throw std::runtime_error("file is read-only");
    }
    Temp temp = create_sibling_temp(path);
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
    verify_unchanged_source(path, original, timestamp, perms);
    commit_replace(temp.path, path);
    temp.owned = false;
}
}
