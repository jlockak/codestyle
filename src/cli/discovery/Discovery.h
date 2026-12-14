#pragma once

#include "cli/discovery/Files.h"
#include "cli/Options.h"
#include "core/Formatter.h"

#include <filesystem>
#include <optional>
#include <string>
#include <vector>

namespace cstyle::cli
{
namespace fs = std::filesystem;
struct Input
{
    fs::path path;
    std::string label;
    Language language;
    cstyle::Settings settings;
    std::string config_source = "defaults";
    std::optional<std::string> staged_bytes;
    bool stdin_input = false;
    bool ignored = false;
};

struct Discovery
{
    fs::path repo_root;
    std::vector<Input> inputs;
    std::vector<fs::path> ignored;
    std::vector<PathError> errors;
    std::size_t discovered_count = 0;
    bool failed = false;
};
cstyle::Settings load_config(const fs::path& path);
Discovery discover_inputs(const Options& options);
bool apply_config(const Options& options, Discovery& discovery);
}
