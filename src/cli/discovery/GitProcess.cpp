#include "cli/discovery/Git.h"

#include <string>
#include <thread>
#include <vector>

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

bool needs_win_quoting(std::string_view arg)
{
    return arg.find_first_of(" \t\"\n\r") != arg.npos;
}

std::string quote_win_arg(std::string_view arg)
{
    if (arg.empty())
    {
        return "\"\"";
    }
    if (!needs_win_quoting(arg))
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

std::string build_win_command(const std::vector<std::string>& args)
{
    std::string cmd = quote_win_arg("git");
    for (const auto& arg : args)
    {
        cmd.push_back(' ');
        cmd.append(quote_win_arg(arg));
    }
    return cmd;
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
struct WinGitPipes
{
    HANDLE in_read = nullptr;
    HANDLE in_write = nullptr;
    HANDLE out_read = nullptr;
    HANDLE out_write = nullptr;
    HANDLE err_read = nullptr;
    HANDLE err_write = nullptr;
    ~WinGitPipes()
    {
        for (HANDLE h :{in_read, in_write, out_read, out_write, err_read, err_write})
        {
            if (h)
            {
                CloseHandle(h);
            }
        }
    }

    bool create()
    {
        SECURITY_ATTRIBUTES sa{};
        sa.nLength = sizeof sa;
        sa.bInheritHandle = TRUE;
        if (!CreatePipe(&in_read, &in_write, &sa, 0) || !CreatePipe(&out_read, &out_write, &sa, 0)
            || !CreatePipe(&err_read, &err_write, &sa, 0))
        {
            return false;
        }
        SetHandleInformation(in_write, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(out_read, HANDLE_FLAG_INHERIT, 0);
        SetHandleInformation(err_read, HANDLE_FLAG_INHERIT, 0);
        return true;
    }

    static void close_handle(HANDLE& handle)
    {
        if (handle)
        {
            CloseHandle(handle);
            handle = nullptr;
        }
    }
};
void finish_win_git_process(WinGitPipes& pipes, PROCESS_INFORMATION& pi, GitProcessResult& result)
{
    std::thread out_thread([&]()
    {
        result.stdout_bytes = drain_pipe(pipes.out_read);
    });
    std::thread err_thread([&]()
    {
        result.stderr_bytes = drain_pipe(pipes.err_read);
    });
    out_thread.join();
    err_thread.join();
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    result.exit_code = static_cast<int>(code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
}

GitProcessResult run_git_windows(const std::vector<std::string>& args)
{
    GitProcessResult result;
    wchar_t git_exe[MAX_PATH];
    if (SearchPathW(nullptr, L"git.exe", nullptr, MAX_PATH, git_exe, nullptr) == 0)
    {
        result.not_found = true;
        return result;
    }
    WinGitPipes pipes;
    if (!pipes.create())
    {
        return result;
    }
    WinGitPipes::close_handle(pipes.in_write);
    std::wstring wcmd = to_wide(build_win_command(args));
    STARTUPINFOW si{};
    si.cb = sizeof si;
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = pipes.in_read;
    si.hStdOutput = pipes.out_write;
    si.hStdError = pipes.err_write;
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
    WinGitPipes::close_handle(pipes.in_read);
    WinGitPipes::close_handle(pipes.out_write);
    WinGitPipes::close_handle(pipes.err_write);
    if (!started)
    {
        if (GetLastError() == ERROR_FILE_NOT_FOUND)
        {
            result.not_found = true;
        }
        return result;
    }
    finish_win_git_process(pipes, pi, result);
    return result;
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

void exec_git_child(const std::vector<std::string>& args, int in_pipe[2], int out_pipe[2], int err_pipe[2])
{
    ::dup2(in_pipe[0], STDIN_FILENO);
    ::dup2(out_pipe[1], STDOUT_FILENO);
    ::dup2(err_pipe[1], STDERR_FILENO);
    for (int fd :{in_pipe[0], in_pipe[1], out_pipe[0], out_pipe[1], err_pipe[0], err_pipe[1]})
    {
        ::close(fd);
    }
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

GitProcessResult run_git_posix(const std::vector<std::string>& args)
{
    GitProcessResult result;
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
        for (int fd :{out_pipe[0], out_pipe[1], err_pipe[0], err_pipe[1], in_pipe[0], in_pipe[1]})
        {
            ::close(fd);
        }
        return result;
    }
    if (pid == 0)
    {
        exec_git_child(args, in_pipe, out_pipe, err_pipe);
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
}
#endif
}
GitProcessResult run_git(const std::vector<std::string>& args)
{
#ifdef _WIN32
    return run_git_windows(args);
#else
    return run_git_posix(args);
#endif
}
}
