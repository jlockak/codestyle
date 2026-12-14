#include "config/Config.h"
#include "cli/discovery/Discovery.h"
#include "cli/discovery/Files.h"
#include "cli/InputRunner.h"
#include "cli/Options.h"
#include "cli/Report.h"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <thread>
#include <unordered_map>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace
{
namespace fs = std::filesystem;
using cstyle::Language;
using cstyle::cli::Discovery;
using cstyle::cli::FileOutcome;
using cstyle::cli::Input;
using cstyle::cli::Mode;
using cstyle::cli::Options;
using cstyle::cli::OutcomeStatus;
using cstyle::cli::RunSummary;
using cstyle::cli::process_input;
using cstyle::cli::ProcessedSlot;
int run_info_command(const Options& options)
{
    if (options.help)
    {
        std::cout << cstyle::cli::usage_text();
    }
    if (options.version)
    {
        std::cout << "CStyle " CSTYLE_VERSION "\n";
    }
    if (options.list_styles)
    {
        for (const auto name : cstyle::config::styles())
        {
            std::cout << name << '\n';
        }
    }
    if (options.mode == Mode::generate)
    {
        try
        {
            const auto settings = options.config ? cstyle::cli::load_config(*options.config) : options.style.value_or(
                cstyle::Settings{}
            );
            std::cout << cstyle::config::generate(settings);
        }
        catch (const std::exception& error)
        {
            std::cerr << error.what() << '\n';
            return 2;
        }
    }
    return std::cout ? 0 : 3;
}

void record_outcome(const Options& options, RunSummary& summary, FileOutcome outcome)
{
    switch (outcome.status)
    {
        case OutcomeStatus::clean:
            ++ summary.clean;
            break;
        case OutcomeStatus::changed:
            ++ summary.changed;
            break;
        case OutcomeStatus::refused:
            ++ summary.refused;
            break;
        case OutcomeStatus::failed:
            ++ summary.failed;
            break;
    }
    if (options.report_json)
    {
        summary.files.push_back(std::move(outcome));
    }
}

void record_discovery_summary(const Options& options, const Discovery& discovery, RunSummary& summary)
{
    for (const auto& ig : discovery.ignored)
    {
        summary.ignored_paths.push_back(cstyle::cli::utf8_path(ig));
    }
    summary.ignored = summary.ignored_paths.size();
    if (options.verbose)
    {
        std::cerr << "discovery: selected=" << discovery.inputs.size() << " ignored=" << summary.ignored << " errors="
            << discovery.errors.size() << '\n';
        for (const auto& ig : summary.ignored_paths)
        {
            std::cerr << "ignored: " << ig << '\n';
        }
    }
    for (const auto& err : discovery.errors)
    {
        FileOutcome failed_outcome;
        failed_outcome.path = err.path.empty() ? std::string("<discovery>") : cstyle::cli::utf8_path(err.path);
        failed_outcome.language = options.language ? (*options.language == Language::c ? "c" : "cpp") : "";
        failed_outcome.status = OutcomeStatus::failed;
        failed_outcome.config_source = "none";
        failed_outcome.diagnostics.push_back({0, 1, 1, err.message});
        summary.files.push_back(std::move(failed_outcome));
        ++summary.failed;
    }
}

std::vector<std::mutex*> build_write_mutexes(
    const Options& options,
    const Discovery& discovery,
    std::unordered_map<std::string,
    std::unique_ptr<std::mutex>>& write_mutex_map
)
{
    std::vector<std::mutex*> write_mutexes(discovery.inputs.size(), nullptr);
    if (options.mode != Mode::write)
    {
        return write_mutexes;
    }
    for (std::size_t i = 0; i < discovery.inputs.size(); ++i)
    {
        if (discovery.inputs[i].ignored || discovery.inputs[i].stdin_input)
        {
            continue;
        }
        const auto key = cstyle::cli::canonical_path_key(discovery.inputs[i].path);
        auto& ptr = write_mutex_map[key];
        if (!ptr)
        {
            ptr = std::make_unique<std::mutex>();
        }
        write_mutexes[i] = ptr.get();
    }
    return write_mutexes;
}
class ParallelQueue
{
public:
    ParallelQueue(std::size_t input_count, std::size_t window) : input_count_(input_count), window_(window), ring_(
        window
    )
    {
    }

    std::optional<std::size_t> next_job()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        cv_work_.wait(lock, [&]()
        {
            return stop_ || (next_dispatch_ < input_count_ && (next_dispatch_ - next_emit_) < window_);
        });
        if (stop_)
        {
            return {};
        }
        return next_dispatch_++;
    }

    void complete(std::size_t index, ProcessedSlot slot)
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            ring_[index % window_] = std::move(slot);
        }
        cv_emit_.notify_one();
    }

    bool take_next(std::size_t& index, ProcessedSlot& slot)
    {
        if (next_emit_ >= input_count_)
        {
            return false;
        }
        {
            std::unique_lock<std::mutex> lock(mutex_);
            cv_emit_.wait(lock, [&]()
            {
                return ring_[next_emit_ % window_].has_value();
            });
            slot = std::move(*ring_[next_emit_ % window_]);
            ring_[next_emit_ % window_].reset();
            index = next_emit_++;
        }
        cv_work_.notify_all();
        return true;
    }

    void shutdown()
    {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            stop_ = true;
        }
        cv_work_.notify_all();
    }
private:
    std::size_t input_count_;
    std::size_t window_;
    std::vector<std::optional<ProcessedSlot>> ring_;
    std::mutex mutex_;
    std::condition_variable cv_work_;
    std::condition_variable cv_emit_;
    std::size_t next_dispatch_ = 0;
    std::size_t next_emit_ = 0;
    bool stop_ = false;
};
template <typename Emit>
void run_parallel(const Options& options, const Discovery& discovery, std::size_t workers, Emit emit_slot)
{
    std::unordered_map<std::string, std::unique_ptr<std::mutex>> write_mutex_map;
    auto write_mutexes = build_write_mutexes(options, discovery, write_mutex_map);
    ParallelQueue queue(discovery.inputs.size(), workers * 4);
    std::vector<std::thread> pool;
    pool.reserve(workers);
    for (std::size_t w = 0; w < workers; ++w)
    {
        pool.emplace_back([&]()
        {
            while (const auto idx = queue.next_job())
            {
                queue.complete(*idx, process_input(discovery.inputs[*idx], options, write_mutexes[*idx]));
            }
        });
    }
    std::size_t index = 0;
    ProcessedSlot slot;
    while (queue.take_next(index, slot))
    {
        emit_slot(index, std::move(slot));
    }
    queue.shutdown();
    for (auto& t : pool)
    {
        t.join();
    }
}

int execute_inputs(const Options& options, const Discovery& discovery, RunSummary& summary)
{
    int status = discovery.failed ? 3 : 0;
    const auto emit_slot = [&](std::size_t index, ProcessedSlot slot)
    {
        if (!slot.stderr_bytes.empty())
        {
            std::cerr << slot.stderr_bytes << std::flush;
        }
        if (!slot.stdout_bytes.empty())
        {
            std::cout << slot.stdout_bytes << std::flush;
            if (!std::cout)
            {
                status = 3;
                return;
            }
        }
        status = std::max(status, slot.exit_code);
        if (!discovery.inputs[index].ignored)
        {
            record_outcome(options, summary, std::move(slot.outcome));
        }
    };
    const std::size_t input_count = discovery.inputs.size();
    const std::size_t workers = (options.stdin_input || input_count <= 1) ? 1 : std::min(options.jobs, input_count);
    if (workers <= 1)
    {
        for (std::size_t i = 0; i < input_count; ++i)
        {
            emit_slot(i, process_input(discovery.inputs[i], options));
        }
    }
    else
    {
        run_parallel(options, discovery, workers, emit_slot);
    }
    return status;
}

int finalize_and_report(
    const Options& options,
    RunSummary& summary,
    std::chrono::steady_clock::time_point start_clock,
    int status
)
{
    summary.processed = summary.clean + summary.changed + summary.refused + summary.failed;
    summary.discovered = summary.processed + summary.ignored;
    std::sort(summary.files.begin(), summary.files.end(), [](const auto& a, const auto& b)
    {
        return a.path < b.path;
    });
    summary.elapsed_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - start_clock
    ).count();
    if (options.report_json)
    {
        std::cout << cstyle::cli::render_json_report(summary) << std::flush;
        if (!std::cout)
        {
            return 3;
        }
    }
    if (options.stats)
    {
        std::cerr << cstyle::cli::render_stats_line(summary);
    }
    return status;
}
}
int main(int argc, char** argv)
{
#ifdef _WIN32
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    Options options;
    try
    {
        options = cstyle::cli::parse_options(cstyle::cli::command_args(argc, argv));
    }
    catch (const std::exception& error)
    {
        std::cerr << error.what() << '\n' << cstyle::cli::usage_text();
        return 2;
    }
    if (options.help || options.version || options.list_styles || options.mode == Mode::generate)
    {
        return run_info_command(options);
    }
    const auto start_clock = std::chrono::steady_clock::now();
    auto discovery = cstyle::cli::discover_inputs(options);
    if (!cstyle::cli::apply_config(options, discovery))
    {
        return 2;
    }
    RunSummary summary;
    record_discovery_summary(options, discovery, summary);
    const int status = execute_inputs(options, discovery, summary);
    return finalize_and_report(options, summary, start_clock, status);
}
