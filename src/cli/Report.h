#pragma once

#include "cstyle/Formatter.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::cli
{
enum class OutcomeStatus
{
    clean, changed, refused, failed
};

struct FileOutcome
{
    std::string path;
    std::string language;
    OutcomeStatus status = OutcomeStatus::clean;
    std::string config_source = "defaults";
    std::vector<cstyle::Diagnostic> diagnostics;
    std::vector<cstyle::Explanation> explanations;
};

struct RunSummary
{
    std::size_t discovered = 0;
    std::size_t ignored = 0;
    std::size_t processed = 0;
    std::size_t clean = 0;
    std::size_t changed = 0;
    std::size_t refused = 0;
    std::size_t failed = 0;
    long long elapsed_ms = 0;
    std::vector<std::string> ignored_paths;
    std::vector<FileOutcome> files;
};
std::string_view status_name(OutcomeStatus status);
std::string_view diagnostic_code(std::string_view message, OutcomeStatus status);
std::string render_json_report(const RunSummary& summary);
std::string render_stats_line(const RunSummary& summary);
}
