#include "Files.h"

#include <algorithm>
#include <chrono>
#include <fstream>
#include <iterator>
#include <stdexcept>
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
        result.append(buffer, static_cast<std::size_t>(input.gcount()));
    if (input.bad() || !input.eof())
        throw std::runtime_error("cannot read input");
    return result;
}

std::string read(const fs::path& path)
{
    std::ifstream input(path, std::ios::binary);
    if (!input)
        throw std::runtime_error("cannot open file");
    return read(input);
}

bool symlink_in_path(const fs::path& path)
{
    for (auto part = fs::absolute(path); part.has_relative_path(); part = part.parent_path())
        if (fs::is_symlink(fs::symlink_status(part)))
            return true;
    return false;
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
            close_temp(handle);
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
            return false;
#else
        const auto written = ::write(handle, bytes.data(), count);
        if (written < 0 && errno == EINTR)
            continue;
#endif
        if (written <= 0)
            return false;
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
        out << "\n\\ No newline at end of file\n";
}
}
void replace(const fs::path& path, std::string_view original, std::string_view formatted, fs::file_time_type timestamp)
{
    const auto perms = fs::status(path).permissions();
    const auto writable = fs::perms::owner_write | fs::perms::group_write | fs::perms::others_write;
    if ((perms & writable) == fs::perms::none)
        throw std::runtime_error("file is read-only");
    Temp temp;
    const auto time = std::chrono::steady_clock::now().time_since_epoch().count();
    for (unsigned attempt = 0; attempt < 32 && !temp.owned; ++attempt)
    {
        temp.path = path.parent_path() / (".cstyle-" + std::to_string(time) + "-" + std::to_string(attempt) + ".tmp");
        temp.handle = open_temp(temp.path);
        temp.owned = temp.handle != invalid_handle;
    }
    if (!temp.owned)
        throw std::runtime_error("cannot create sibling temporary file");
    if (!write_temp(temp.handle, formatted, perms))
        throw std::runtime_error("cannot write sibling temporary file");
    const auto closed = close_temp(temp.handle);
    temp.handle = invalid_handle;
    if (!closed)
        throw std::runtime_error("cannot close sibling temporary file");
    if (symlink_in_path(path) || !fs::is_regular_file(path) || fs::last_write_time(path) != timestamp || read(path)
        != original || fs::last_write_time(path) != timestamp || fs::status(path).permissions() != perms)
        throw std::runtime_error("source changed before replacement");
#ifdef _WIN32
    if (!ReplaceFileW(path.c_str(), temp.path.c_str(), nullptr, 0, nullptr, nullptr))
        throw std::runtime_error("cannot replace original file (" + std::to_string(GetLastError()) + ")");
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
        ++prefix;
    std::size_t suffix = 0;
    while (suffix < old_lines.size() - prefix && suffix < new_lines.size() - prefix && old_lines[old_lines.size() - 1
        - suffix] == new_lines[new_lines.size() - 1 - suffix])
        ++suffix;
    const auto begin = prefix > 3 ? prefix - 3 : 0;
    const auto context = std::min<std::size_t>(3, suffix);
    const auto old_end = old_lines.size() - suffix;
    const auto new_end = new_lines.size() - suffix;
    const auto old_count = old_end + context - begin;
    const auto new_count = new_end + context - begin;
    out << "--- a/" << label << "\n+++ b/" << label << '\n' << "@@ -" << begin + (old_count != 0) << ',' << old_count
        << " +" << begin + (new_count != 0) << ',' << new_count << " @@\n";
    for (auto i = begin; i < prefix; ++i)
        line(out, ' ', old_lines[i]);
    for (auto i = prefix; i < old_end; ++i)
        line(out, '-', old_lines[i]);
    for (auto i = prefix; i < new_end; ++i)
        line(out, '+', new_lines[i]);
    for (auto i = old_end; i < old_end + context; ++i)
        line(out, ' ', old_lines[i]);
}
}
