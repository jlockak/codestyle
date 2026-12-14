#include "core/syntax/TypeRoleAnalysis.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace cstyle::detail
{
namespace
{
bool cast_position(const LayoutContext& ctx, std::size_t open, std::size_t close)
{
    const auto before = previous_code(ctx.parts, open);
    if (before != missing && ctx.parts[before].role != Role::binary && ctx.parts[before].role != Role::prefix
        && !one_of(part_text(ctx.parts, before), {"return", "co_return", "throw", "(", "[", ",", "?", ":"}))
    {
        return false;
    }
    const auto after = close + 1;
    return after < ctx.parts.size() && (ctx.parts[after].token.kind == Kind::identifier || ctx.parts[after].token.kind
        == Kind::number || ctx.parts[after].token.kind == Kind::literal
        || one_of(part_text(ctx.parts, after), {"(", "-", "+", "!", "~", "*", "&", "++", "--"}));
}

bool abstract_pointer_body_valid(const LayoutContext& ctx, std::size_t open, std::size_t close)
{
    bool saw_star = false;
    for (auto j = open + 1; j < close; ++j)
    {
        const auto t = part_text(ctx.parts, j);
        if (one_of(t, {"*", "&", "&&"}))
        {
            saw_star = true;
            continue;
        }
        if (saw_star)
        {
            if (!one_of(t, {"const", "volatile", "restrict", "__restrict", "__restrict__"}))
            {
                return false;
            }
            continue;
        }
        if (ctx.parts[j].token.kind != Kind::identifier && !type_word(t) && t != "::" && !ctx.parts[j].angle)
        {
            return false;
        }
    }
    return saw_star;
}

bool abstract_pointer(const LayoutContext& ctx, std::size_t i)
{
    const auto open = ctx.parts[i].parent;
    if (open == missing || part_text(ctx.parts, open) != "(" || ctx.parts[open].match == missing)
    {
        return false;
    }
    const auto close = ctx.parts[open].match;
    const auto before = previous_code(ctx.parts, open);
    const bool type_op = before != missing && one_of(part_text(ctx.parts, before), {"sizeof", "alignof", "_Alignof"});
    if (!type_op && !cast_position(ctx, open, close))
    {
        return false;
    }
    const auto first = part_text(ctx.parts, open + 1);
    if (ctx.parts[open + 1].token.kind != Kind::identifier && !type_word(first))
    {
        return false;
    }
    return abstract_pointer_body_valid(ctx, open, close);
}

bool cast_end(const LayoutContext& ctx, std::size_t close)
{
    const auto open = ctx.parts[close].match;
    if (!cast_position(ctx, open, close) || open + 1 == close)
    {
        return false;
    }
    if (type_word(part_text(ctx.parts, open + 1)))
    {
        for (auto j = open + 2; j < close; ++j)
        {
            if (!type_word(part_text(ctx.parts, j)) && ctx.parts[j].role != Role::declarator)
            {
                return false;
            }
        }
        return true;
    }
    return open + 2 < close && abstract_pointer(ctx, close - 1);
}

bool is_operator_token(std::string_view token)
{
    return one_of(
        token,
        {
            "+",
            "-",
            "*",
            "&",
            "++",
            "--",
            "!",
            "~",
            "&&",
            "||",
            "/",
            "%",
            "^",
            "|",
            "=",
            "+=",
            "-=",
            "*=",
            "/=",
            "%=",
            "&=",
            "|=",
            "^=",
            "<<=",
            ">>=",
            "<<",
            ">>",
            "==",
            "!=",
            "<",
            ">",
            "<=",
            ">=",
            "<=>",
            "?",
            ":"
        }
    );
}

void update_declaration_state(
    const LayoutContext& ctx,
    std::string_view current,
    std::string_view previous,
    bool& declaration
)
{
    const bool is_type_tok = type_word(current) || std::find(ctx.type_names.begin(), ctx.type_names.end(), current)
        != ctx.type_names.end();
    if ((is_type_tok && (type_word(previous) || previous.empty()
        || one_of(previous, {"(", ",", "{", "}", ";", "=", "<"}))) || (one_of(current, {"const", "volatile"})
        && previous != ")"))
    {
        declaration = true;
    }
    if (one_of(current, {"=", ";", "{", "}", "return", ")", "?", ":"}))
    {
        declaration = false;
    }
}

bool operator_expects_operand(const LayoutContext& ctx, std::size_t prev_idx, std::string_view previous)
{
    if (prev_idx == missing)
    {
        return true;
    }
    const auto prior_role = ctx.parts[prev_idx].role;
    if (prior_role == Role::prefix || prior_role == Role::binary)
    {
        return true;
    }
    return one_of(
        previous,
        {"(", "[", "{", "}", ";", ",", "return", "throw", "case", "co_return", ".*", "->*", "else", "do"}
    ) || (previous == ")" && control(part_text(ctx.parts, previous_code(ctx.parts, ctx.parts[prev_idx].match))));
}

Role classify_operator_role(
    const LayoutContext& ctx,
    std::string_view current,
    std::size_t prev_idx,
    std::string_view previous
)
{
    const bool expects_operand = operator_expects_operand(ctx, prev_idx, previous);
    if (current == "++" || current == "--")
    {
        return expects_operand ? Role::prefix : Role::postfix;
    }
    if (current == "!" || current == "~" || (expects_operand && one_of(current, {"+", "-", "*", "&"})))
    {
        return Role::prefix;
    }
    return Role::binary;
}

bool is_declarator_punct(const LayoutContext& ctx, std::size_t i, std::string_view current, bool declaration)
{
    if (!one_of(current, {"*", "&", "&&"}))
    {
        return false;
    }
    return declaration || abstract_pointer(ctx, i) || (ctx.language == Language::cpp && qualified_type(ctx.parts, i));
}

void skip_nested_group_backward(const LayoutContext& ctx, std::size_t& j, std::string_view current)
{
    if (one_of(current, {")", "]", "}"}) && ctx.parts[j].match != missing)
    {
        j = ctx.parts[j].match;
    }
    else if (ctx.parts[j].angle && one_of(current, {">", ">>"}))
    {
        if (const auto open = angle_opener(ctx.parts, j); open != missing)
        {
            j = open;
        }
    }
}

bool is_incomplete_operator(const LayoutContext& ctx, std::size_t i)
{
    if (ctx.parts[i].frozen || ctx.parts[i].label || ctx.parts[i].role != Role::binary || part_text(ctx.parts, i)
        == ":")
    {
        return false;
    }
    auto next = i + 1;
    while (next < ctx.parts.size() && comment(ctx.parts[next]))
    {
        ++next;
    }
    const auto tok = part_text(ctx.parts, next);
    return one_of(tok, {";", "}", "]"}) || (tok == ")" && !one_of(part_text(ctx.parts, i), {"<", ">"}));
}
}
void collect_declared_type_names(LayoutContext& ctx)
{
    for (std::size_t i = 0; i + 1 < ctx.parts.size(); ++i)
    {
        if (one_of(part_text(ctx.parts, i), {"class", "struct", "union", "enum", "typename"}) && ctx.parts[i
            + 1].token.kind == Kind::identifier)
        {
            ctx.type_names.push_back(part_text(ctx.parts, i + 1));
        }
        else if (ctx.language == Language::cpp && i + 2 < ctx.parts.size() && part_text(ctx.parts, i) == "using"
            && ctx.parts[i + 1].token.kind == Kind::identifier && part_text(ctx.parts, i + 2) == "=")
        {
            ctx.type_names.push_back(part_text(ctx.parts, i + 1));
        }
    }
}

void assign_token_role(LayoutContext& ctx, std::size_t i, bool& declaration)
{
    auto& part = ctx.parts[i];
    const auto current = part.text;
    const auto prev_idx = previous_code(ctx.parts, i);
    const auto previous = part_text(ctx.parts, prev_idx);
    update_declaration_state(ctx, current, previous, declaration);
    if (current == ")")
    {
        part.cast = cast_end(ctx, i);
    }
    if (is_declarator_punct(ctx, i, current, declaration))
    {
        part.role = Role::declarator;
        return;
    }
    if (!part.angle && !part.label && previous != "operator" && is_operator_token(current))
    {
        part.role = classify_operator_role(ctx, current, prev_idx, previous);
    }
}

void mark_roles(LayoutContext& ctx)
{
    bool declaration = false;
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        const auto& part = ctx.parts[i];
        if (part.token.kind != Kind::directive && !comment(part) && part.token.kind != Kind::bom)
        {
            assign_token_role(ctx, i, declaration);
        }
    }
}

void mark_class_inheritance_colon(LayoutContext& ctx, std::size_t brace_idx)
{
    for (auto j = previous_code(ctx.parts, brace_idx); j != missing && ctx.parts[j].parent
        == ctx.parts[brace_idx].parent; j = previous_code(ctx.parts, j))
    {
        const auto current = part_text(ctx.parts, j);
        if (one_of(current, {";", "{"}) || ctx.parts[j].template_head)
        {
            return;
        }
        if (current == ":" && !ctx.parts[j].label)
        {
            ctx.parts[j].inheritance_colon = true;
            return;
        }
        skip_nested_group_backward(ctx, j, current);
    }
}

void mark_inheritance_colons(LayoutContext& ctx)
{
    if (ctx.language != Language::cpp)
    {
        return;
    }
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (part_text(ctx.parts, i) == "{" && ctx.parts[i].scope == Scope::type)
        {
            mark_class_inheritance_colon(ctx, i);
        }
    }
}

std::size_t incomplete_expression(const LayoutContext& ctx)
{
    for (std::size_t i = 0; i + 1 < ctx.parts.size(); ++i)
    {
        if (is_incomplete_operator(ctx, i))
        {
            return i;
        }
    }
    return missing;
}
}
