#include "cli/InputRunner.h"

#include "cli/discovery/Files.h"

#include <iostream>
#include <sstream>
#include <stdexcept>

namespace cstyle::cli
{
namespace
{
struct OutputStreams
{
    std::ostringstream stdout_stream;
    std::ostringstream stderr_stream;
};
std::string read_input_bytes(const Input& input)
{
    if (input.staged_bytes)
    {
        return *input.staged_bytes;
    }
    if (input.stdin_input)
    {
        return cstyle::cli::read(std::cin);
    }
    return cstyle::cli::read(input.path);
}

void emit_result_diagnostics(
    const Input& input,
    const Options& options,
    const cstyle::Result& result,
    std::ostream& stderr_stream
)
{
    const bool quiet_stderr = options.report_json && !options.verbose;
    if (!quiet_stderr)
    {
        for (const auto& entry : result.diagnostics)
        {
            stderr_stream << input.label << ':' << entry.line << ':' << entry.column << ": " << entry.message << '\n';
        }
    }
    if (options.explain && !options.report_json)
    {
        for (const auto& ex : result.explanations)
        {
            stderr_stream << input.label << ':' << ex.line << ':' << ex.column << ": explain " << ex.rule << " ("
                << ex.setting << ")\n";
        }
    }
}

void apply_changed_outcome(
    const Input& input,
    const Options& options,
    const std::string& original,
    const cstyle::Result& result,
    ProcessedSlot& slot
)
{
    OutputStreams streams;
    const bool quiet_stderr = options.report_json && !options.verbose;
    slot.outcome.status = OutcomeStatus::changed;
    if (options.mode == Mode::check)
    {
        slot.outcome.diagnostics.push_back({0, 1, 1, "formatting differs"});
        if (!quiet_stderr)
        {
            streams.stderr_stream << input.label << ": formatting differs\n";
        }
    }
    if (options.verbose)
    {
        streams.stderr_stream << input.label << ": outcome=changed\n";
    }
    if (options.mode == Mode::diff)
    {
        cstyle::cli::diff(streams.stdout_stream, input.label, original, result.bytes);
    }
    if (options.mode == Mode::write)
    {
        const auto timestamp = fs::last_write_time(input.path);
        cstyle::cli::replace(input.path, original, result.bytes, timestamp);
    }
    slot.stdout_bytes.append(streams.stdout_stream.str());
    slot.stderr_bytes.append(streams.stderr_stream.str());
    slot.exit_code = (options.mode == Mode::check || options.mode == Mode::diff) ? 1 : 0;
}

void handle_format_result(
    const Input& input,
    const Options& options,
    const std::string& original,
    const cstyle::Result& result,
    ProcessedSlot& slot
)
{
    OutputStreams streams;
    slot.outcome.diagnostics = result.diagnostics;
    slot.outcome.explanations = result.explanations;
    emit_result_diagnostics(input, options, result, streams.stderr_stream);
    if (options.mode == Mode::print)
    {
        streams.stdout_stream << result.bytes;
    }
    if (!result.safe())
    {
        slot.outcome.status = OutcomeStatus::refused;
        if (options.verbose && !result.diagnostics.empty())
        {
            streams.stderr_stream << input.label << ": outcome=refused (" << result.diagnostics.front().message
                << ")\n";
        }
        slot.exit_code = 3;
    }
    else if (result.bytes == original)
    {
        slot.outcome.status = OutcomeStatus::clean;
        if (options.verbose)
        {
            streams.stderr_stream << input.label << ": outcome=clean\n";
        }
    }
    slot.stdout_bytes = streams.stdout_stream.str();
    slot.stderr_bytes = streams.stderr_stream.str();
    if (result.safe() && result.bytes != original)
    {
        apply_changed_outcome(input, options, original, result, slot);
    }
}

void process_active_input(const Input& input, const Options& options, std::mutex* write_mutex, ProcessedSlot& slot)
{
    if (options.verbose)
    {
        slot.stderr_bytes = input.label + ": language=" + slot.outcome.language + " config=" + input.config_source
            + '\n';
    }
    std::unique_lock<std::mutex> write_lock;
    if (write_mutex)
    {
        write_lock = std::unique_lock<std::mutex>(*write_mutex);
    }
    if (!input.stdin_input && !input.staged_bytes && (cstyle::cli::symlink_in_path(input.path)
        || !fs::is_regular_file(input.path)))
    {
        throw std::runtime_error("input is no longer a regular file");
    }
    const auto original = read_input_bytes(input);
    const auto result = cstyle::format(
        original,
        input.language,
        input.settings,
        options.line_ranges,
        options.byte_ranges,
        options.explain
    );
    const auto prefix_err = std::move(slot.stderr_bytes);
    handle_format_result(input, options, original, result, slot);
    slot.stderr_bytes = prefix_err + slot.stderr_bytes;
}
}
ProcessedSlot process_input(const Input& input, const Options& options, std::mutex* write_mutex)
{
    ProcessedSlot slot;
    slot.outcome.path = input.label;
    slot.outcome.language = input.language == Language::c ? "c" : "cpp";
    slot.outcome.config_source = input.config_source;
    const bool quiet_stderr = options.report_json && !options.verbose;
    try
    {
        if (input.ignored)
        {
            if (input.stdin_input && options.mode == Mode::print)
            {
                slot.stdout_bytes = cstyle::cli::read(std::cin);
            }
            return slot;
        }
        process_active_input(input, options, write_mutex, slot);
    }
    catch (const std::exception& error)
    {
        slot.outcome.status = OutcomeStatus::failed;
        slot.outcome.diagnostics.push_back({0, 1, 1, error.what()});
        if (!quiet_stderr)
        {
            slot.stderr_bytes += input.label + ": " + error.what() + '\n';
        }
        slot.exit_code = 3;
    }
    return slot;
}
}
