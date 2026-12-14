#include "core/model/LayoutPolicy.h"

namespace cstyle::detail
{
Wrap list_policy(const Settings& settings, ListKind kind)
{
    switch (kind)
    {
        case ListKind::template_parameters:
            return settings.template_parameters;
        case ListKind::template_arguments:
            return settings.template_arguments;
        case ListKind::function_parameters:
            return settings.function_parameters;
        case ListKind::call_arguments:
            return settings.call_arguments;
        case ListKind::constructor_initializers:
            return settings.constructor_initializers;
        case ListKind::base_classes:
            return settings.base_classes;
        case ListKind::braced_initializers:
            return settings.braced_initializers;
        case ListKind::enum_members:
            return settings.enum_members_one_per_line ? Wrap::always : Wrap::legacy;
    }
    return Wrap::legacy;
}

unsigned max_inline_items(const Settings& settings, ListKind kind)
{
    if (kind == ListKind::function_parameters)
    {
        return settings.function_parameters_max_inline;
    }
    if (kind == ListKind::call_arguments)
    {
        return settings.call_arguments_max_inline;
    }
    return 0;
}

bool is_fallback_list(const LayoutContext& ctx, std::size_t i)
{
    if (i == 0)
    {
        return false;
    }
    if (part_text(ctx.parts, i) == "{")
    {
        return ctx.parts[i].scope == Scope::initializer && part_text(ctx.parts, i + 1) != "}";
    }
    if (part_text(ctx.parts, i) != "(" || part_text(ctx.parts, i + 1) == ")")
    {
        return false;
    }
    const auto prev = part_text(ctx.parts, i - 1);
    return (!control(prev) && ctx.parts[i - 1].token.kind == Kind::identifier
        && !one_of(prev, {"return", "co_return", "throw", "sizeof", "alignof", "decltype", "requires"}))
        || one_of(prev, {")", "]", ">", ">>"});
}

bool is_member_call_operator(const LayoutContext& ctx, std::size_t i, std::string_view word)
{
    if (!one_of(word, {".", "->"}) || i + 1 >= ctx.parts.size() || ctx.parts[i + 1].token.kind != Kind::identifier)
    {
        return false;
    }
    auto open = i + 2;
    if (open < ctx.parts.size() && ctx.parts[open].angle_close != missing)
    {
        open = ctx.parts[open].angle_close + 1;
    }
    return part_text(ctx.parts, open) == "(";
}

Wrap expression_policy(const LayoutContext& ctx, std::size_t i)
{
    const auto word = part_text(ctx.parts, i);
    if (ctx.parts[i].ternary_operator)
    {
        return ctx.settings.ternary_operators;
    }
    if (one_of(word, {"&&", "||"}) && ctx.parts[i].role == Role::binary)
    {
        return ctx.settings.boolean_operators;
    }
    if (ctx.settings.call_chains != Wrap::legacy && is_member_call_operator(ctx, i, word))
    {
        return ctx.settings.call_chains;
    }
    return Wrap::legacy;
}

bool expression_break(const LayoutContext& ctx, std::size_t i)
{
    if (expression_policy(ctx, i) != Wrap::legacy)
    {
        return true;
    }
    return ctx.parts[i].role == Role::binary
        && one_of(
            part_text(ctx.parts, i),
            {"+", "-", "*", "/", "%", "&&", "||", "&", "|", "^", "==", "!=", "<", "<=", ">", ">=", "<<", ">>"}
        );
}

std::string_view list_setting_name(ListKind kind)
{
    switch (kind)
    {
        case ListKind::template_parameters:
            return "wrapping.template_parameters";
        case ListKind::template_arguments:
            return "wrapping.template_arguments";
        case ListKind::function_parameters:
            return "wrapping.function_parameters";
        case ListKind::call_arguments:
            return "wrapping.call_arguments";
        case ListKind::constructor_initializers:
            return "wrapping.constructor_initializers";
        case ListKind::base_classes:
            return "wrapping.base_classes";
        case ListKind::braced_initializers:
            return "wrapping.braced_initializers";
        case ListKind::enum_members:
            return "wrapping.enum_members_one_per_line";
    }
    return "untraced";
}
}
