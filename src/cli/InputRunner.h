#pragma once

#include "cli/discovery/Discovery.h"
#include "cli/Options.h"
#include "cli/Report.h"

#include <mutex>
#include <string>

namespace cstyle::cli
{
struct ProcessedSlot
{
    int exit_code = 0;
    FileOutcome outcome;
    std::string stdout_bytes;
    std::string stderr_bytes;
};
ProcessedSlot process_input(const Input& input, const Options& options, std::mutex* write_mutex = nullptr);
}
