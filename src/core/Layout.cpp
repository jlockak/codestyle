#include "core/rewrite/BraceInsertion.h"
#include "core/syntax/LayoutAnnotate.h"
#include "core/syntax/LayoutClassify.h"
#include "core/model/LayoutModel.h"
#include "core/render/LayoutRender.h"
#include "core/lex/Lexer.h"
#include "core/rewrite/OutputValidation.h"
#include "core/rewrite/PostLayout.h"
#include "core/lex/Text.h"

#include <algorithm>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cstyle
{
namespace
{
using detail::has_line;
using detail::Kind;
using detail::LayoutContext;
using detail::line_at;
using detail::line_starts;
using detail::one_of;
Result fail_result(std::string_view source, std::size_t offset, std::string message)
{
    return {std::string(source), {detail::diagnostic(source, offset, std::move(message))}};
}

bool collect_active_ranges(
    std::string_view source,
    const std::vector<std::size_t>& starts,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges,
    std::vector<LineRange>& active,
    std::string& message
)
{
    for (const auto& range : line_ranges)
    {
        if (range.start == 0 || range.end < range.start)
        {
            message = "invalid line range";
            return false;
        }
        active.push_back(range);
    }
    for (const auto& range : byte_ranges)
    {
        if (range.offset > source.size() || range.length > source.size() - range.offset)
        {
            message = "invalid byte range";
            return false;
        }
        const auto begin_line = range.offset == source.size() ? starts.size() : line_at(starts, range.offset) + 1;
        const auto end_off = range.length == 0 ? range.offset : range.offset + range.length - 1;
        const auto end_line = end_off == source.size() ? starts.size() : line_at(starts, end_off) + 1;
        active.push_back({begin_line, std::max(begin_line, end_line)});
    }
    return true;
}

bool apply_ranges(
    LayoutContext& ctx,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges,
    std::string& message
)
{
    if (line_ranges.empty() && byte_ranges.empty())
    {
        return true;
    }
    const auto starts = line_starts(ctx.source);
    std::vector<LineRange> active;
    if (!collect_active_ranges(ctx.source, starts, line_ranges, byte_ranges, active, message))
    {
        return false;
    }
    for (auto& part : ctx.parts)
    {
        if (part.frozen)
        {
            part.in_range = false;
            continue;
        }
        const auto first = line_at(starts, part.token.begin) + 1;
        const auto last = part.token.end > part.token.begin ? line_at(starts, part.token.end - 1) + 1 : first;
        part.in_range = std::ranges::any_of(active, [&](const LineRange& r)
        {
            return first <= r.end && last >= r.start;
        });
    }
    return true;
}

bool valid_settings(const Settings& settings)
{
    struct Bound
    {
        unsigned value;
        unsigned min_val;
        unsigned max_val;
    };
    const Bound bounds[] = {
        {settings.indent_size, 1, 16},
        {settings.max_line_length, 1, 10000},
        {settings.continuation, 1, 64},
        {settings.between_functions, 0, 16},
        {settings.between_types, 0, 16},
        {settings.max_consecutive, 0, 16},
        {settings.preprocessor_indent_size, 1, 16},
    };
    return std::ranges::all_of(bounds, [](const Bound& b)
    {
        return b.value >= b.min_val && b.value <= b.max_val;
    });
}

bool contains_c_trigraph(std::string_view source, std::size_t& err_offset)
{
    for (auto i = source.find("??"); i != source.npos; i = source.find("??", i + 1))
    {
        if (i + 2 < source.size() && std::string_view("=/\'()!<>-").find(source[i + 2]) != source.npos)
        {
            err_offset = i;
            return true;
        }
    }
    return false;
}

bool validate_format_inputs(
    std::string_view source,
    Language language,
    const Settings& settings,
    std::size_t& err_offset,
    std::string& err_message
)
{
    if (!valid_settings(settings))
    {
        err_offset = 0;
        err_message = "invalid formatting settings";
        return false;
    }
    if (const auto nul = source.find('\0'); nul != source.npos)
    {
        err_offset = nul;
        err_message = "NUL byte in source";
        return false;
    }
    if (language == Language::c && contains_c_trigraph(source, err_offset))
    {
        err_message = "C trigraphs are unsupported";
        return false;
    }
    for (auto i = source.find('\\'); i != source.npos; i = source.find('\\', i + 1))
    {
        const auto after = source.find_first_not_of(" \t", i + 1);
        if (after != source.npos && after > i + 1 && has_line(source.substr(after, 1)))
        {
            err_offset = i;
            err_message = "escaped newline with trailing whitespace is unsupported";
            return false;
        }
    }
    return true;
}

void lex_into_parts(LayoutContext& ctx)
{
    for (const auto& token : detail::lex(ctx.source, ctx.language))
    {
        if (token.kind != Kind::whitespace)
        {
            ctx.parts.push_back({token, token.spelling(ctx.source)});
        }
    }
}

bool verify_brace_plan(const LayoutContext& first, const LayoutContext& second, const detail::BraceInsertionPlan& plan)
{
    if (second.parts.size() != plan.inserted_is_open.size())
    {
        return false;
    }
    std::size_t orig_idx = 0;
    for (std::size_t idx = 0; idx < second.parts.size(); ++idx)
    {
        if (plan.inserted_is_open[idx])
        {
            if (!one_of(second.parts[idx].text, {"{", "}"}))
            {
                return false;
            }
        }
        else
        {
            if (orig_idx >= first.parts.size() || second.parts[idx].token.kind != first.parts[orig_idx].token.kind
                || second.parts[idx].text != first.parts[orig_idx].text)
            {
                return false;
            }
            ++orig_idx;
        }
    }
    return orig_idx == first.parts.size();
}

void run_post_passes(const LayoutContext& ctx, std::string& output)
{
    detail::align_output(ctx, output);
    detail::sort_includes_output(ctx, output);
    detail::reflow_comment_output(ctx, output);
}

void merge_explanations(const LayoutContext& src, LayoutContext& dst)
{
    for (const auto& item : src.explanations)
    {
        const bool seen = std::any_of(dst.explanations.begin(), dst.explanations.end(), [&](const auto& e)
        {
            return e.line == item.line && e.column == item.column && e.rule == item.rule && e.setting == item.setting;
        });
        if (!seen)
        {
            dst.explanations.push_back(item);
        }
    }
}

void finalize_explanations(std::string_view source, std::string_view output, std::vector<Explanation>& explanations)
{
    if (output == source)
    {
        explanations.clear();
        return;
    }
    if (explanations.empty())
    {
        explanations.push_back({1, 1, "untraced", "untraced"});
    }
    std::stable_sort(explanations.begin(), explanations.end(), [](const auto& a, const auto& b)
    {
        if (a.line != b.line)
        {
            return a.line < b.line;
        }
        if (a.column != b.column)
        {
            return a.column < b.column;
        }
        if (a.rule != b.rule)
        {
            return a.rule < b.rule;
        }
        return a.setting < b.setting;
    });
}

bool format_with_inserted_braces(
    LayoutContext& layout,
    const detail::BraceInsertionPlan& plan,
    bool has_ranges,
    std::string& output,
    std::string& err_msg
)
{
    LayoutContext second{plan.rewritten, layout.language, layout.settings};
    second.trace = layout.trace;
    second.explain_source = layout.source;
    second.explain_insertions = plan.explain_insertions;
    lex_into_parts(second);
    if (!verify_brace_plan(layout, second, plan))
    {
        err_msg = "brace insertion token validation failed";
        return false;
    }
    if (!detail::annotate_syntax(second).empty())
    {
        err_msg = "brace insertion produced invalid layout";
        return false;
    }
    detail::classify_syntax(second);
    if (has_ranges)
    {
        for (std::size_t idx = 0; idx < second.parts.size(); ++idx)
        {
            second.parts[idx].in_range = plan.in_range[idx];
        }
    }
    output = detail::render_layout(second);
    run_post_passes(second, output);
    if (output != layout.source && (layout.line_sensitive || second.line_sensitive))
    {
        err_msg = "line-dependent macro prevents formatting";
        return false;
    }
    if (!detail::validates_output(second, output))
    {
        err_msg = "formatted token validation failed";
        return false;
    }
    if (layout.trace)
    {
        merge_explanations(second, layout);
    }
    return true;
}

bool format_plain_output(LayoutContext& layout, std::string_view source, std::string& output, std::string& err_message)
{
    output = detail::render_layout(layout);
    run_post_passes(layout, output);
    if (output != source && layout.line_sensitive)
    {
        err_message = "line-dependent macro prevents formatting";
        return false;
    }
    if (!detail::validates_output(layout, output))
    {
        err_message = "formatted token validation failed";
        return false;
    }
    return true;
}
}
Result format(
    std::string_view source,
    Language language,
    const Settings& settings,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges,
    bool explain
)
{
    LayoutContext layout{source, language, settings};
    layout.trace = explain;
    std::size_t err_offset = 0;
    std::string err_message;
    if (!validate_format_inputs(source, language, settings, err_offset, err_message))
    {
        return fail_result(source, err_offset, std::move(err_message));
    }
    lex_into_parts(layout);
    if (const auto problem = detail::annotate_syntax(layout); !problem.empty())
    {
        return fail_result(source, layout.error, std::string(problem));
    }
    detail::classify_syntax(layout);
    if (!apply_ranges(layout, line_ranges, byte_ranges, err_message))
    {
        return fail_result(source, 0, std::move(err_message));
    }
    detail::BraceInsertionPlan plan;
    const bool inserted_braces = settings.insert_control_braces && detail::prepare_brace_insertions(layout, plan);
    std::string output;
    const bool ok = inserted_braces ? format_with_inserted_braces(
        layout,
        plan,
        !line_ranges.empty()
            || !byte_ranges.empty(),
        output,
        err_message
    ) : format_plain_output(layout, source, output, err_message);
    if (!ok)
    {
        return fail_result(source, 0, std::move(err_message));
    }
    if (explain)
    {
        finalize_explanations(source, output, layout.explanations);
    }
    return {std::move(output), {}, std::move(layout.explanations)};
}

Result format(
    std::string_view source,
    Language language,
    const Settings& settings,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges
)
{
    return format(source, language, settings, line_ranges, byte_ranges, false);
}

Result format(std::string_view source, Language language, const Settings& settings)
{
    return format(source, language, settings, {}, {}, false);
}
}
