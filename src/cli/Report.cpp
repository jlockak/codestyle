#include "cli/Report.h"

#include <array>
#include <cstdio>

namespace cstyle::cli
{
namespace
{
using namespace std::literals;
struct DiagnosticRule
{
    std::string_view needle;
    std::string_view code;
};
constexpr std::array refusal_rules = {
    DiagnosticRule{"invalid token"sv, "CSTYLE_LEX_ERROR"sv},
    DiagnosticRule{"NUL byte"sv, "CSTYLE_LEX_ERROR"sv},
    DiagnosticRule{"trigraphs"sv, "CSTYLE_LEX_ERROR"sv},
    DiagnosticRule{"escaped newline"sv, "CSTYLE_LEX_ERROR"sv},
    DiagnosticRule{"conditional "sv, "CSTYLE_PREPROCESSOR_SCOPE"sv},
    DiagnosticRule{"directive"sv, "CSTYLE_PREPROCESSOR_SCOPE"sv},
    DiagnosticRule{"cstyle:"sv, "CSTYLE_EXCLUSION_ERROR"sv},
    DiagnosticRule{"excluded region"sv, "CSTYLE_EXCLUSION_ERROR"sv},
    DiagnosticRule{"range"sv, "CSTYLE_RANGE_ERROR"sv},
    DiagnosticRule{"line-dependent"sv, "CSTYLE_LINE_SENSITIVE"sv},
    DiagnosticRule{"validation failed"sv, "CSTYLE_VALIDATION_FAILED"sv},
};
struct JsonEscape
{
    unsigned char ch;
    std::string_view escaped;
};
constexpr std::array json_escapes = {
    JsonEscape{'"', "\\\""sv},
    JsonEscape{'\\', "\\\\"sv},
    JsonEscape{'\b', "\\b"sv},
    JsonEscape{'\f', "\\f"sv},
    JsonEscape{'\n', "\\n"sv},
    JsonEscape{'\r', "\\r"sv},
    JsonEscape{'\t', "\\t"sv},
};
void append_json_string(std::string& out, std::string_view text)
{
    out.push_back('"');
    for (const unsigned char ch : text)
    {
        bool matched = false;
        for (const auto& entry : json_escapes)
        {
            if (ch == entry.ch)
            {
                out.append(entry.escaped);
                matched = true;
                break;
            }
        }
        if (matched)
        {
            continue;
        }
        if (ch < 0x20)
        {
            char buf[7];
            std::snprintf(buf, sizeof buf, "\\u%04x", static_cast<unsigned>(ch));
            out.append(buf);
        }
        else
        {
            out.push_back(static_cast<char>(ch));
        }
    }
    out.push_back('"');
}

void append_json_totals(std::string& out, const RunSummary& summary)
{
    out.append("{\n  \"schema_version\": 1,\n  \"tool\": \"CStyle\",\n  \"version\": ");
    append_json_string(out, CSTYLE_VERSION);
    out.append(",\n  \"mode\": \"check\",\n  \"totals\": {\n");
    out.append("    \"discovered\": " + std::to_string(summary.discovered) + ",\n");
    out.append("    \"ignored\": " + std::to_string(summary.ignored) + ",\n");
    out.append("    \"processed\": " + std::to_string(summary.processed) + ",\n");
    out.append("    \"clean\": " + std::to_string(summary.clean) + ",\n");
    out.append("    \"changed\": " + std::to_string(summary.changed) + ",\n");
    out.append("    \"refused\": " + std::to_string(summary.refused) + ",\n");
    out.append("    \"failed\": " + std::to_string(summary.failed) + ",\n");
    out.append("    \"elapsed_ms\": " + std::to_string(summary.elapsed_ms) + "\n  },\n  \"ignored\": [");
}

void append_json_diagnostics(std::string& out, const FileOutcome& file)
{
    for (std::size_t d = 0; d < file.diagnostics.size(); ++d)
    {
        const auto& diag = file.diagnostics[d];
        if (d > 0)
        {
            out.push_back(',');
        }
        out.append("\n        {\"code\": ");
        append_json_string(out, diagnostic_code(diag.message, file.status));
        out.append(", \"line\": " + std::to_string(diag.line));
        out.append(", \"column\": " + std::to_string(diag.column));
        out.append(", \"message\": ");
        append_json_string(out, diag.message);
        out.push_back('}');
    }
}

void append_json_explanations(std::string& out, const FileOutcome& file)
{
    for (std::size_t e = 0; e < file.explanations.size(); ++e)
    {
        const auto& ex = file.explanations[e];
        if (e > 0)
        {
            out.push_back(',');
        }
        out.append("\n        {\"line\": " + std::to_string(ex.line));
        out.append(", \"column\": " + std::to_string(ex.column));
        out.append(", \"rule\": ");
        append_json_string(out, ex.rule);
        out.append(", \"setting\": ");
        append_json_string(out, ex.setting);
        out.push_back('}');
    }
}

void append_json_file(std::string& out, const FileOutcome& file)
{
    out.append("\n    {\n      \"path\": ");
    append_json_string(out, file.path);
    out.append(",\n      \"language\": ");
    append_json_string(out, file.language);
    out.append(",\n      \"status\": ");
    append_json_string(out, status_name(file.status));
    out.append(",\n      \"config\": ");
    append_json_string(out, file.config_source);
    out.append(",\n      \"diagnostics\": [");
    append_json_diagnostics(out, file);
    out.append(file.diagnostics.empty() ? "],\n      \"explanations\": [" : "\n      ],\n      \"explanations\": [");
    append_json_explanations(out, file);
    out.append(file.explanations.empty() ? "]\n    }" : "\n      ]\n    }");
}
}
std::string_view status_name(OutcomeStatus status)
{
    switch (status)
    {
        case OutcomeStatus::clean:
            return "clean";
        case OutcomeStatus::changed:
            return "changed";
        case OutcomeStatus::refused:
            return "refused";
        case OutcomeStatus::failed:
            return "failed";
    }
    return "failed";
}

std::string_view diagnostic_code(std::string_view message, OutcomeStatus status)
{
    if (status == OutcomeStatus::changed)
    {
        return "CSTYLE_FORMAT_DIFFERS";
    }
    if (status == OutcomeStatus::failed)
    {
        if (message.find("merge conflict") != message.npos)
        {
            return "CSTYLE_CONFLICT_ERROR";
        }
        if (message.find("unknown extension") != message.npos)
        {
            return "CSTYLE_EXTENSION_ERROR";
        }
        return "CSTYLE_IO_ERROR";
    }
    for (const auto& rule : refusal_rules)
    {
        if (message.find(rule.needle) != message.npos)
        {
            return rule.code;
        }
    }
    return "CSTYLE_SYNTAX_ERROR";
}

std::string render_json_report(const RunSummary& summary)
{
    std::string out;
    append_json_totals(out, summary);
    for (std::size_t i = 0; i < summary.ignored_paths.size(); ++i)
    {
        if (i > 0)
        {
            out.push_back(',');
        }
        out.append("\n    ");
        append_json_string(out, summary.ignored_paths[i]);
    }
    out.append(summary.ignored_paths.empty() ? "],\n  \"files\": [" : "\n  ],\n  \"files\": [");
    for (std::size_t i = 0; i < summary.files.size(); ++i)
    {
        if (i > 0)
        {
            out.push_back(',');
        }
        append_json_file(out, summary.files[i]);
    }
    out.append(summary.files.empty() ? "]\n}\n" : "\n  ]\n}\n");
    return out;
}

std::string render_stats_line(const RunSummary& summary)
{
    return "stats: discovered=" + std::to_string(summary.discovered) + " ignored=" + std::to_string(summary.ignored)
        + " processed=" + std::to_string(summary.processed) + " clean=" + std::to_string(summary.clean) + " changed="
        + std::to_string(summary.changed) + " refused=" + std::to_string(summary.refused) + " failed="
        + std::to_string(summary.failed) + " elapsed=" + std::to_string(summary.elapsed_ms) + "ms\n";
}
}
