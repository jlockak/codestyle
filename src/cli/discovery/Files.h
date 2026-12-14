#pragma once

#include <filesystem>
#include <functional>
#include <iosfwd>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::cli
{
namespace fs = std::filesystem;
std::string read(std::istream& input);
std::string read(const fs::path& path);
bool symlink_in_path(const fs::path& path);
fs::path path_from_utf8(std::string_view value);
std::string utf8_path(const fs::path& path);
std::string canonical_path_key(const fs::path& path);
struct IgnoreRule
{
    struct Token
    {
        enum class Kind
        {
            literal, star, question
        };
        Kind kind;
        char ch = '\0';
    };

    struct Segment
    {
        bool double_star = false;
        std::vector<Token> tokens;
    };
    std::vector<Segment> segments;
    bool negated = false;
    bool dir_only = false;
    bool anchored = false;
};

struct IgnoreFile
{
    fs::path directory;
    std::vector<IgnoreRule> rules;
    bool has_negation = false;
};

class IgnoreMatcher
{
public:
    using FileLoader = std::function<std::optional<std::string>(const fs::path& dir)>;
    explicit IgnoreMatcher(fs::path invocation_root, bool disabled = false, FileLoader loader = {});
    bool is_ignored(const fs::path& path, bool is_dir, const fs::path& extra_boundary = {});
    bool has_negations_for(const fs::path& directory, const fs::path& extra_boundary = {});
    fs::path boundary_for(const fs::path& start_dir, const fs::path& extra_boundary = {}) const;
private:
    const IgnoreFile& load_dir(const fs::path& dir);
    fs::path invocation_root_;
    bool disabled_ = false;
    FileLoader loader_;
    std::map<std::string, IgnoreFile> cache_;
};

struct SelectedPath
{
    fs::path path;
    bool explicit_path = false;
};

struct PathError
{
    fs::path path;
    std::string message;
};

struct SelectionReport
{
    std::vector<SelectedPath> selected;
    std::vector<fs::path> ignored;
    std::vector<PathError> errors;
    std::size_t discovered_count = 0;
    bool failed = false;
};
SelectionReport collect_paths(
    const std::vector<fs::path>& inputs,
    bool recursive,
    bool no_ignore,
    bool(* include_file)(const fs::path& path, bool explicit_path),
    std::ostream& errors
);
void replace(const fs::path& path, std::string_view original, std::string_view formatted, fs::file_time_type timestamp);
void diff(std::ostream& out, std::string_view label, std::string_view before, std::string_view after);
}
