#pragma once

#include "cli/discovery/Files.h"

#include <filesystem>
#include <iosfwd>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::cli
{
namespace fs = std::filesystem;
struct GitProcessResult
{
    int exit_code = -1;
    std::string stdout_bytes;
    std::string stderr_bytes;
    bool not_found = false;
};

struct GitInput
{
    fs::path repo_root;
    std::string repo_rel_path;
    fs::path abs_path;
    std::optional<std::string> staged_bytes;
};

struct GitSelection
{
    fs::path repo_root;
    std::vector<GitInput> selected;
    std::vector<fs::path> ignored;
    std::vector<PathError> errors;
    std::size_t discovered_count = 0;
    bool failed = false;
};
GitProcessResult run_git(const std::vector<std::string>& args);
std::optional<std::string> read_git_index_blob(const fs::path& repo_root, std::string_view repo_rel_path);
GitSelection collect_git_paths(
    bool staged,
    bool no_ignore,
    bool(* include_file)(const fs::path& path, bool explicit_path),
    std::ostream& errors
);
}
