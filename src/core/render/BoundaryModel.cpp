#include "core/render/BoundaryModel.h"

#include "core/syntax/LayoutClassify.h"
#include "core/model/LayoutPolicy.h"
#include "core/model/LayoutSpacing.h"

#include <algorithm>
#include <optional>
#include <string_view>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
bool brace_newline(const Settings& settings, Scope scope)
{
    switch (scope)
    {
        case Scope::function:
            return settings.break_functions;
        case Scope::type:
        case Scope::enumeration:
            return settings.break_types;
        case Scope::namespc:
            return settings.break_namespaces;
        case Scope::lambda:
            return settings.break_lambdas;
        case Scope::initializer:
            return settings.break_initializers;
        default:
            return settings.break_controls;
    }
}

bool is_attached_continuation_keyword(
    const Settings& settings,
    const Part& left,
    std::string_view a,
    std::string_view b
)
{
    return a == "}" && block(left.scope) && ((b == "else" && !settings.else_own_line) || (b == "catch"
        && !settings.catch_own_line));
}

bool is_compact_brace_endpoint(const Part& left, const Part& right, std::string_view a, std::string_view b)
{
    return (a == "{" && left.compact_brace) || (b == "}" && right.compact_brace);
}

bool is_block_brace_endpoint(const Part& left, const Part& right, std::string_view a, std::string_view b)
{
    return (a == "{" && block(left.scope)) || (b == "}" && block(right.scope));
}

std::optional<bool> opening_brace_or_continuation_newline(
    const Settings& settings,
    const Part& left,
    const Part& right,
    std::string_view a,
    std::string_view b
)
{
    if (is_attached_continuation_keyword(settings, left, a, b))
    {
        return false;
    }
    if (b == "{")
    {
        return brace_newline(settings, right.scope);
    }
    return {};
}

std::optional<bool> brace_endpoint_newline(const Part& left, const Part& right, std::string_view a, std::string_view b)
{
    if (is_compact_brace_endpoint(left, right, a, b))
    {
        return false;
    }
    if (is_block_brace_endpoint(left, right, a, b))
    {
        return true;
    }
    return {};
}

bool has_forced_prefix_newline(const Part& left, const Part& right)
{
    return left.macro_wrapper || right.macro_wrapper || right.unbraced;
}

bool breaks_after_closing_brace(const LayoutContext& ctx, const Part& left, std::string_view b)
{
    if (part_text(ctx.parts, &left - ctx.parts.data()) != "}" || !block(left.scope))
    {
        return false;
    }
    if (left.scope == Scope::lambda || left.scope == Scope::requires_body)
    {
        return false;
    }
    return !one_of(b, {";", ",", ")", "]"}) && !(b == "while" && part_text(ctx.parts, left.match - 1) == "do");
}

bool newline_before(const LayoutContext& ctx, std::size_t i)
{
    const auto a = part_text(ctx.parts, i - 1);
    const auto b = part_text(ctx.parts, i);
    const auto& left = ctx.parts[i - 1];
    const auto& right = ctx.parts[i];
    if (has_forced_prefix_newline(left, right))
    {
        return true;
    }
    if (const auto open_rule = opening_brace_or_continuation_newline(ctx.settings, left, right, a, b))
    {
        return *open_rule;
    }
    if (left.label || left.template_head)
    {
        return true;
    }
    if (const auto brace_rule = brace_endpoint_newline(left, right, a, b))
    {
        return *brace_rule;
    }
    if (a == ";" && (left.parent == missing || part_text(ctx.parts, left.parent) == "{"))
    {
        return true;
    }
    return breaks_after_closing_brace(ctx, left, b);
}

bool alignment_enabled(const Settings& settings)
{
    return settings.align_assignments || settings.align_declarations || settings.align_trailing_comments;
}

unsigned alignment_blank(const LayoutContext& ctx, std::size_t i)
{
    if (!alignment_enabled(ctx.settings) || ctx.settings.max_consecutive == 0)
    {
        return 0;
    }
    const unsigned lines = line_breaks(part_gap(ctx.source, ctx.parts, i));
    return lines > 1 ? std::min(lines - 1, ctx.settings.max_consecutive) : 0;
}

unsigned definition_spacing_lines(const LayoutContext& ctx, const Part& left, const Part& right, std::size_t i)
{
    unsigned extra = 0;
    if (left.definition_end == right.definition_start && left.parent == right.parent)
    {
        if (right.definition_start == Definition::function)
        {
            extra = ctx.settings.between_functions;
        }
        else if (right.definition_start == Definition::type)
        {
            extra = ctx.settings.between_types;
        }
    }
    return 1 + std::max(alignment_blank(ctx, i), std::min(extra, ctx.settings.max_consecutive));
}

std::optional<Boundary> trivia_boundary(
    const LayoutContext& ctx,
    const Part& left,
    const Part& right,
    std::string_view gap_bytes,
    std::size_t i
)
{
    if (ctx.settings.preprocessor_indent != PreprocessorIndent::preserve && (right.token.kind == Kind::directive
        || left.token.kind == Kind::directive))
    {
        const unsigned count = std::max(1u, std::min(line_breaks(gap_bytes), 1u + ctx.settings.max_consecutive));
        return Boundary{count, false, false, left.token.kind == Kind::line_comment};
    }
    if (left.token.kind == Kind::line_comment)
    {
        return Boundary{1 + alignment_blank(ctx, i), false, false, true};
    }
    if (comment(left) || comment(right))
    {
        return has_line(gap_bytes) ? Boundary{1 + alignment_blank(ctx, i)} : Boundary{0, true};
    }
    return {};
}

Boundary initial_part_boundary(const LayoutContext& ctx, const Part& right)
{
    const bool preserve_directive = right.token.kind == Kind::directive && ctx.settings.preprocessor_indent
        == PreprocessorIndent::preserve;
    return {0, false, !right.in_range || right.frozen || preserve_directive};
}

Boundary boundary(const LayoutContext& ctx, std::size_t i)
{
    const auto& right = ctx.parts[i];
    if (i == 0)
    {
        return initial_part_boundary(ctx, right);
    }
    if (preserve_part_gap(ctx.source, ctx.parts, ctx.settings, i))
    {
        return {0, false, true};
    }
    const auto& left = ctx.parts[i - 1];
    if (left.token.kind == Kind::bom)
    {
        return {};
    }
    const auto gap_bytes = part_gap(ctx.source, ctx.parts, i);
    if (left.in_range != right.in_range)
    {
        return {has_line(gap_bytes) ? 1u : 0u, false, false, false};
    }
    if (const auto trivia = trivia_boundary(ctx, left, right, gap_bytes, i))
    {
        return *trivia;
    }
    if (newline_before(ctx, i))
    {
        return {definition_spacing_lines(ctx, left, right, i)};
    }
    return {0, spaced(ctx, i) || would_join(ctx.language, left, right)};
}

void compute_flat_offsets(const LayoutContext& ctx, Flat& flat)
{
    const auto count = ctx.parts.size();
    flat.boundary.reserve(count);
    flat.before.resize(count);
    flat.after.resize(count);
    flat.line_end.resize(count);
    flat.hard_end.resize(count);
    flat.next_operator.resize(count);
    std::size_t width = 0;
    for (std::size_t i = 0; i < count; ++i)
    {
        const auto target = boundary(ctx, i);
        flat.boundary.push_back(target);
        if (target.space)
        {
            ++width;
        }
        flat.before[i] = width;
        width += ctx.parts[i].token.kind == Kind::bom ? 0 : part_text(ctx.parts, i).size();
        flat.after[i] = width;
    }
}

bool breaks_hard_line(const LayoutContext& ctx, const Flat& flat, std::size_t i)
{
    return flat.boundary[i].lines || flat.boundary[i].preserve || has_line(part_text(ctx.parts, i))
        || ctx.parts[i].token.kind == Kind::line_comment;
}
}
Flat flat_layout(const LayoutContext& ctx)
{
    Flat flat;
    compute_flat_offsets(ctx, flat);
    const auto count = ctx.parts.size();
    auto end = count;
    auto hard_end = count;
    auto operator_index = count;
    for (std::size_t i = count; i > 0;)
    {
        --i;
        flat.line_end[i] = end;
        flat.hard_end[i] = hard_end;
        flat.next_operator[i] = operator_index;
        if (expression_break(ctx, i))
        {
            operator_index = i;
        }
        if (breaks_hard_line(ctx, flat, i))
        {
            hard_end = i;
        }
        if (breaks_hard_line(ctx, flat, i) || ctx.parts[i].token.kind == Kind::block_comment)
        {
            end = i;
            operator_index = count;
        }
    }
    return flat;
}
}
