#include "core/model/LayoutExplain.h"

#include "core/model/LayoutPolicy.h"

#include <optional>
#include <utility>

namespace cstyle::detail
{
namespace
{
using ExplainPair = std::pair<std::string_view, std::string_view>;
bool is_initializer_brace_boundary(const Part& left, const Part& right)
{
    return (left.text == "{" && left.scope == Scope::initializer) || (right.text == "}" && right.scope
        == Scope::initializer);
}

std::optional<ExplainPair> explain_angle_or_init_spacing(const Part& left, const Part& right)
{
    if (right.text == "{" && right.scope == Scope::lambda)
    {
        return ExplainPair{"brace_placement", "braces.lambdas"};
    }
    if (right.angle && right.text == "<")
    {
        return ExplainPair{
            "spacing",
            left.text == "template" ? "spacing.after_template_keyword" : "spacing.before_template_brackets"
        };
    }
    if ((left.angle && left.text == "<") || right.angle)
    {
        return ExplainPair{"spacing", "spacing.inside_angles"};
    }
    if (is_initializer_brace_boundary(left, right))
    {
        return ExplainPair{"spacing", "spacing.inside_braced_initializers"};
    }
    return {};
}

std::optional<ExplainPair> explain_delim_spacing(const Part& left, const Part& right)
{
    if (const auto init_or_angle = explain_angle_or_init_spacing(left, right))
    {
        return *init_or_angle;
    }
    const auto a = left.text;
    const auto b = right.text;
    if (b == "]" || a == "[")
    {
        return ExplainPair{"spacing", "spacing.inside_brackets"};
    }
    if (a == "(" || b == ")")
    {
        return ExplainPair{"spacing", "spacing.inside_parens"};
    }
    if (a == ",")
    {
        return ExplainPair{"spacing", "spacing.after_comma"};
    }
    return {};
}

std::optional<ExplainPair> explain_role_spacing(const Part& left, const Part& right)
{
    if (left.role == Role::declarator || right.role == Role::declarator)
    {
        const bool is_ptr = left.role == Role::declarator ? (left.text == "*") : (right.text == "*");
        return ExplainPair{
            "declarations",
            is_ptr ? "declarations.pointer_alignment" : "declarations.reference_alignment"
        };
    }
    if (left.role == Role::binary || right.role == Role::binary)
    {
        return ExplainPair{"spacing", "spacing.binary_operators"};
    }
    if (left.role == Role::prefix)
    {
        return ExplainPair{"spacing", "spacing.after_unary_operators"};
    }
    return {};
}

ExplainPair explain_spacing(const LayoutContext& ctx, std::size_t index)
{
    const auto& left = ctx.parts[index - 1];
    const auto& right = ctx.parts[index];
    if (const auto delim = explain_delim_spacing(left, right))
    {
        return *delim;
    }
    if (right.text == ":" && right.inheritance_colon)
    {
        return {"spacing", "spacing.before_inheritance_colon"};
    }
    if (const auto role_pair = explain_role_spacing(left, right))
    {
        return *role_pair;
    }
    if (left.cast)
    {
        return {"spacing", "spacing.after_cast"};
    }
    if (right.text == "(")
    {
        return {"spacing", control(left.text) ? "spacing.before_control_parens" : "spacing.before_function_parens"};
    }
    return {"spacing", "spacing.tokens"};
}

std::string_view scope_brace_setting_name(Scope scope)
{
    switch (scope)
    {
        case Scope::function:
            return "braces.functions";
        case Scope::type:
        case Scope::enumeration:
            return "braces.types";
        case Scope::namespc:
            return "braces.namespaces";
        case Scope::lambda:
            return "braces.lambdas";
        case Scope::initializer:
            return "braces.initializers";
        default:
            return "braces.controls";
    }
}

std::string_view brace_setting(const LayoutContext& ctx, std::size_t index)
{
    const auto& left = ctx.parts[index - 1];
    const auto& right = ctx.parts[index];
    if (left.text == "}" && (right.text == "else" || right.text == "catch"))
    {
        return right.text == "else" ? "braces.else" : "braces.catch";
    }
    if (right.compact_brace || left.compact_brace)
    {
        const bool is_lambda = left.scope == Scope::lambda || right.scope == Scope::lambda;
        return is_lambda ? "braces.compact_empty_lambdas" : "braces.compact_empty_functions";
    }
    return scope_brace_setting_name(right.scope == Scope::none ? left.scope : right.scope);
}

bool try_explain_wrap_or_expr(const LayoutContext& ctx, const ExplainGapContext& gap_ctx, std::size_t offset)
{
    if (gap_ctx.colon_before)
    {
        explain_at(ctx, offset, "list_wrapping", "wrapping.constructor_initializer_colon");
        return true;
    }
    if (gap_ctx.wrapped_boundary)
    {
        const auto setting = gap_ctx.wrapped_close ? "wrapping.closing_delimiters" : (gap_ctx.wrapped_group ? list_setting_name(
            gap_ctx.wrapped_group->kind
        ) : "general.max_line_length");
        explain_at(ctx, offset, "list_wrapping", setting);
        return true;
    }
    if (gap_ctx.expr_break)
    {
        const auto v = part_text(ctx.parts, gap_ctx.index);
        const auto setting = (v == "?" || v == ":") ? "wrapping.ternary_operators" : ((v == "." || v
            == "->") ? "wrapping.call_chains" : "wrapping.boolean_operators");
        explain_at(ctx, offset, "expression_wrapping", setting);
        return true;
    }
    return false;
}

bool is_brace_gap_edit(const LayoutContext& ctx, std::size_t i)
{
    if (i == 0)
    {
        return false;
    }
    const auto a = part_text(ctx.parts, i - 1);
    const auto b = part_text(ctx.parts, i);
    return b == "{" || (a == "}" && (b == "else" || b == "catch")) || ctx.parts[i].compact_brace || ctx.parts[i
        - 1].compact_brace;
}

void explain_line_or_spacing_edit(
    const LayoutContext& ctx,
    const ExplainGapContext& gap_ctx,
    std::string_view orig,
    std::size_t offset
)
{
    const auto i = gap_ctx.index;
    if (gap_ctx.lines > 1)
    {
        explain_at(ctx, offset, "blank_lines", "general.between_functions");
        return;
    }
    const bool had_line = has_line(orig);
    if (gap_ctx.lines == 1)
    {
        explain_at(ctx, offset, had_line ? "indentation" : "line_break", "general.indent_size");
        return;
    }
    if (gap_ctx.lines == 0 && had_line && !gap_ctx.space)
    {
        explain_at(ctx, offset, "line_join", "general.max_line_length");
        return;
    }
    if (i > 0)
    {
        const auto [rule, setting] = explain_spacing(ctx, i);
        explain_at(ctx, offset, rule, setting);
        return;
    }
    explain_at(ctx, offset, "untraced", "untraced");
}
}
void explain_gap_edit(const LayoutContext& ctx, const ExplainGapContext& gap_ctx)
{
    const auto i = gap_ctx.index;
    if (!ctx.trace || i >= ctx.parts.size())
    {
        return;
    }
    const auto orig = part_gap(ctx.source, ctx.parts, i);
    if (gap_ctx.emitted == orig)
    {
        return;
    }
    const auto offset = ctx.parts[i].token.begin;
    if (try_explain_wrap_or_expr(ctx, gap_ctx, offset))
    {
        return;
    }
    if (is_brace_gap_edit(ctx, i))
    {
        explain_at(ctx, offset, "brace_placement", brace_setting(ctx, i));
        return;
    }
    explain_line_or_spacing_edit(ctx, gap_ctx, orig, offset);
}
}
