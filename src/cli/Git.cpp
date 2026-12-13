#include "Git.h"

#include <algorithm>
#include <map>
#include <ostream>
#include <set>
#include <string>
#include <thread>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <cerrno>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace cstyle::cli
{
namespace
{
#ifdef _WIN32
std::wstring to_wide(std::string_view utf8)
{
    if (utf8.empty())
    {
        return {};
    }
    const int needed = MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), nullptr, 0);
    std::wstring wide(needed > 0 ? static_cast<std::size_t>(needed) : 0, L'\0');
    if (needed > 0)
    {
        MultiByteToWideChar(CP_UTF8, 0, utf8.data(), static_cast<int>(utf8.size()), wide.data(), needed);
    }
    return wide;
}

std::string quote_win_arg(std::string_view arg)
{
    if (arg.empty())
    {
        return "\"\"";
    }
    bool needs_quotes = false;
    for (const char c : arg)
    {
        if (c == ' ' || c == '\t' || c == '"' || c == '\n' || c == '\r')
        {
            needs_quotes = true;
            break;
        }
    }
    if (!needs_quotes)
    {
        return std::string(arg);
    }
    std::string out = "\"";
    std::size_t slashes = 0;
    for (const char c : arg)
    {
        if (c == '\\')
        {
            ++slashes;
        }
        else if (c == '"')
        {
            out.append(slashes * 2 + 1, '\\');
            out.push_back('"');
            slashes = 0;
        }
        else
        {
            out.append(slashes, '\\');
            out.push_back(c);
            slashes = 0;
        }
    }
    out.append(slashes * 2, '\\');
    out.push_back('"');
    return out;
}

std::string drain_pipe(HANDLE handle)
{
    std::string out;
    char buf[16384];
    DWORD bytes = 0;
    while (ReadFile(handle, buf, sizeof buf, &bytes, nullptr) && bytes > 0)
    {
        out.append(buf, bytes);
    }
    return out;
}
#else
std::string drain_fd(int fd)
{
    std::string out;
    char buf[16384];
    for (;;)
    {
        const ssize_t n = ::read(fd, buf, sizeof buf);
        if (n > 0)
        {
            out.append(buf, static_cast<std::size_t>(n));
        }
        else if (n < 0 && errno == EINTR)
        {
            continue;
        }
        else
        {
            break;
        }
    }
    return out;
}
#endif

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
}
GitProcessResult run_git(const std::vector<std::string>& args)
{
    GitProcessResult result;
#ifdef _WIN32
    wchar_t git_exe[MAX_PATH];
    if (SearchPathW(nullptr, L"git.exe", nullptr, MAX_PATH, git_exe, nullptr) == 0)
    {
        result.not_found = true;
        return result;
    }
    SECURITY_ATTRIBUTES sa{};
    sa.nLength = sizeof sa;
    sa.bInheritHandle = TRUE;
    HANDLE in_read = nullptr, in_write = nullptr;
    HANDLE out_read = nullptr, out_write = nullptr;
    HANDLE err_read = nullptr, err_write = nullptr;
    if (!CreatePipe(&in_read, &in_write, &sa, 0) || !CreatePipe(&out_read, &out_write, &sa, 0)
        || !CreatePipe(&err_read, &err_write, &sa, 0))
    {
        if (in_read)
        {
            CloseHandle(in_read);
        }
        if (in_write)
        {
            CloseHandle(in_write);
        }
        if (out_read)
        {
            CloseHandle(out_read);
        }
        if (out_write)
        {
            CloseHandle(out_write);
        }
        if (err_read)
        {
            CloseHandle(err_read);
        }
        if (err_write)
        {
            CloseHandle(err_write);
        }
        return result;
    }
    SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
    SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0);
    // Close stdin write end so child gets immediate EOF.
    CloseHandle(in_write);
    std::string cmd = quote_win_arg("git");
    for (const auto& arg : args)
    {
        cmd.push_back(' ');
        cmd.append(quote_win_arg(arg));
    }
    std::wstring wcmd = to_wide(cmd);
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in_read;
    si.hStdOutput = out_write;
    si.hStdError = err_write;
    PROCESS_INFORMATION pi{};
    const BOOL started = CreateProcessW(
        git_exe,
        wcmd.data(),
        nullptr,
        nullptr,
        TRUE,
        CREATE_NO_WINDOW,
        nullptr,
        nullptr,
        &si,
        &pi
    );
    CloseHandle(in_read);
    CloseHandle(out_write);
    CloseHandle(err_write);
    if (!started)
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND)
        {
            result.not_found = true;
        }
        CloseHandle(out_read);
        CloseHandle(err_read);
        return result;
    }
    std::thread out_thread([&]()
    {
        result.stdout_bytes = drain_pipe(out_read);
    });
    std::thread err_thread([&]()
    {
        result.stderr_bytes = drain_pipe(err_read);
    });
    out_thread.join();
    err_thread.join();
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exit_code = static_cast<int>(code);
    CloseHandle(out_read);
    CloseHandle(err_read);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return result;
#else
    int out_pipe[2] = {-1, -1};
    int err_pipe[2] = {-1, -1};
    int in_pipe[2] = {-1, -1};
    if (::pipe(out_pipe) != 0 || ::pipe(err_pipe) != 0 || ::pipe(in_pipe) != 0)
    {
        return result;
    }
    const pid_t pid = ::fork();
    if (pid < 0)
    {
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        ::close(in_pipe[0]);
        ::close(in_pipe[1]);
        return result;
    }
    if (pid == 0)
    {
        ::dup2(in_pipe[0], STDIN_FILENO);
        ::dup2(out_pipe[1], STDOUT_FILENO);
        ::dup2(err_pipe[1], STDERR_FILENO);
        ::close(in_pipe[0]);
        ::close(in_pipe[1]);
        ::close(out_pipe[0]);
        ::close(out_pipe[1]);
        ::close(err_pipe[0]);
        ::close(err_pipe[1]);
        std::vector<char*> argv;
        std::string prog = "git";
        argv.push_back(prog.data());
        std::vector<std::string> copy = args;
        for (auto& s : copy)
        {
            argv.push_back(s.data());
        }
        argv.push_back(nullptr);
        ::execvp("git", argv.data());
        ::_exit(errno == ENOENT ? 127 : 126);
    }
    ::close(in_pipe[0]);
    ::close(in_pipe[1]);
    ::close(out_pipe[1]);
    ::close(err_pipe[1]);
    std::thread out_thread([&]()
    {
        result.stdout_bytes = drain_fd(out_pipe[0]);
    });
    std::thread err_thread([&]()
    {
        result.stderr_bytes = drain_fd(err_pipe[0]);
    });
    out_thread.join();
    err_thread.join();
    ::close(out_pipe[0]);
    ::close(err_pipe[0]);
    int status = 0;
    while (::waitpid(pid, &status, 0) < 0 && errno == EINTR)
    {
        continue;
    }
    if (WIFEXITED(status))
    {
        result.exit_code = WEXITSTATUS(status);
        if (result.exit_code == 127)
        {
            result.not_found = true;
        }
    }
    return result;
#endif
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
    const auto top_res = run_git({"-C", utf8_path(fs::current_path()), "rev-parse", "--show-toplevel"});
    if (top_res.not_found)
    {
        errors << "git executable not found\n";
        selection.errors.push_back({{}, "git executable not found"});
        selection.failed = true;
        return selection;
    }
    if (top_res.exit_code != 0)
    {
        errors << "not inside a git repository\n";
        selection.errors.push_back({{}, "not inside a git repository"});
        selection.failed = true;
        return selection;
    }
    const auto top_str = trim_line(top_res.stdout_bytes);
    selection.repo_root = fs::absolute(path_from_utf8(top_str)).lexically_normal();
    const auto top = utf8_path(selection.repo_root);
    std::string base_tree = "HEAD";
    const auto head_res = run_git({"-C", top, "rev-parse", "--verify", "HEAD"});
    if (head_res.exit_code != 0)
    {
        const auto empty_res = run_git({"-C", top, "hash-object", "-t", "tree", "--stdin"});
        if (empty_res.exit_code != 0)
        {
            errors << "cannot determine repository base tree\n";
            selection.failed = true;
            return selection;
        }
        base_tree = trim_line(empty_res.stdout_bytes);
    }
    std::set<std::string> conflicted;
    const auto unmerged_res = run_git({"-C", top, "ls-files", "--unmerged", "-z"});
    if (unmerged_res.exit_code != 0)
    {
        errors << "git ls-files failed: " << trim_line(unmerged_res.stderr_bytes) << '\n';
        selection.failed = true;
        return selection;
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
    std::set<std::string> binary_paths;
    std::vector<std::string> numstat_args = {"-C", top, "diff"};
    if (staged)
    {
        numstat_args.emplace_back("--cached");
    }
    numstat_args.emplace_back("--numstat");
    numstat_args.emplace_back("-z");
    numstat_args.emplace_back("-M");
    numstat_args.push_back(base_tree);
    const auto numstat_res = run_git(numstat_args);
    if (numstat_res.exit_code == 0)
    {
        const auto fields = split_nul(numstat_res.stdout_bytes);
        for (std::size_t i = 0; i < fields.size(); ++i)
        {
            const auto entry = fields[i];
            const auto tab1 = entry.find('\t');
            if (tab1 == entry.npos)
            {
                continue;
            }
            const auto tab2 = entry.find('\t', tab1 + 1);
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
    }
    std::vector<std::string> diff_args = {"-C", top, "diff"};
    if (staged)
    {
        diff_args.emplace_back("--cached");
    }
    diff_args.emplace_back("--raw");
    diff_args.emplace_back("-z");
    diff_args.emplace_back("-M");
    diff_args.push_back(base_tree);
    const auto raw_res = run_git(diff_args);
    if (raw_res.exit_code != 0)
    {
        errors << "git diff failed: " << trim_line(raw_res.stderr_bytes) << '\n';
        selection.failed = true;
        return selection;
    }
    IgnoreMatcher::FileLoader index_ignore_loader;
    if (staged)
    {
        index_ignore_loader = [&](const fs::path& dir)->std::optional<std::string>
        {
            const auto rel_dir = repo_rel_dir(selection.repo_root, dir);
            const std::string ignore_rel = rel_dir.empty() ? ".cstyleignore" : rel_dir + "/.cstyleignore";
            return read_git_index_blob(selection.repo_root, ignore_rel);
        };
    }
    IgnoreMatcher matcher(fs::current_path(), no_ignore, std::move(index_ignore_loader));
    std::map<std::string, GitInput> unique_selected;
    std::map<std::string, fs::path> unique_ignored;
    std::map<std::string, fs::path> unique_discovered;
    const auto raw_fields = split_nul(raw_res.stdout_bytes);
    for (std::size_t i = 0; i + 1 < raw_fields.size();)
    {
        const auto header = raw_fields[i];
        const auto path1 = raw_fields[i + 1];
        i += 2;
        if (!header.starts_with(':'))
        {
            continue;
        }
        // :<old_mode> <new_mode> <old_sha> <new_sha> <status>
        const auto s1 = header.find(' ');
        const auto s2 = s1 == header.npos ? header.npos : header.find(' ', s1 + 1);
        const auto s3 = s2 == header.npos ? header.npos : header.find(' ', s2 + 1);
        const auto s4 = s3 == header.npos ? header.npos : header.find(' ', s3 + 1);
        if (s1 == header.npos || s2 == header.npos || s3 == header.npos || s4 == header.npos)
        {
            continue;
        }
        const auto new_mode = header.substr(s1 + 1, s2 - (s1 + 1));
        const auto status = header.substr(s4 + 1);
        std::string_view target = path1;
        if (!status.empty() && (status[0] == 'R' || status[0] == 'C'))
        {
            if (i >= raw_fields.size())
            {
                break;
            }
            target = raw_fields[i++];
        }
        if (status.empty() || status[0] == 'D' || status[0] == 'U' || new_mode == "000000" || new_mode == "120000"
            || new_mode == "160000")
        {
            continue;
        }
        const std::string target_str(target);
        if (conflicted.count(target_str) || binary_paths.count(target_str))
        {
            continue;
        }
        const auto abs_path = (selection.repo_root / path_from_utf8(target_str)).lexically_normal();
        if (include_file && !include_file(abs_path, false))
        {
            continue;
        }
        if (!staged)
        {
            if (symlink_in_path(abs_path))
            {
                continue;
            }
            std::error_code ec;
            const auto st = fs::symlink_status(abs_path, ec);
            if (ec || fs::is_symlink(st) || !fs::is_regular_file(st))
            {
                continue;
            }
        }
        const auto key = canonical_path_key(abs_path);
        unique_discovered.try_emplace(key, abs_path);
        if (matcher.is_ignored(abs_path, false, selection.repo_root))
        {
            if (unique_selected.find(key) == unique_selected.end())
            {
                unique_ignored.try_emplace(key, abs_path);
            }
            continue;
        }
        std::optional<std::string> blob;
        if (staged)
        {
            blob = read_git_index_blob(selection.repo_root, target_str);
            if (!blob)
            {
                continue;
            }
        }
        unique_selected.try_emplace(key, GitInput{selection.repo_root, target_str, abs_path, std::move(blob)});
    }
    selection.discovered_count = unique_discovered.size();
    for (auto& [key, item] : unique_selected)
    {
        selection.selected.push_back(std::move(item));
    }
    for (auto& [key, path] : unique_ignored)
    {
        selection.ignored.push_back(std::move(path));
    }
    return selection;
}
}
