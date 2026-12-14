#include "core/model/LayoutSpacing.h"

#include <optional>

namespace cstyle::detail
{
namespace
{
std::optional<bool> spaced_compact_or_label(const Part& left, const Part& right)
{
    if ((left.text == "{" && left.compact_brace) || (right.text == "}" && right.compact_brace))
    {
        return left.text != "{" || right.text != "}";
    }
    if (right.label)
    {
        return false;
    }
    return {};
}

std::optional<bool> spaced_scope_or_operator(const LayoutContext& ctx, std::size_t index)
{
    const auto& left = ctx.parts[index - 1];
    const auto& right = ctx.parts[index];
    if (const auto compact_or_label = spaced_compact_or_label(left, right))
    {
        return *compact_or_label;
    }
    if (right.text == "{" && right.scope == Scope::lambda)
    {
        return true;
    }
    if (right.text == "::" && (left.role == Role::binary
        || one_of(left.text, {"return", "co_return", "throw", "new", "delete"})))
    {
        return true;
    }
    return {};
}

std::optional<bool> spaced_angle_interior(const LayoutContext& ctx, const Part& left, const Part& right)
{
    if (left.angle && left.text == "<")
    {
        return ctx.settings.space_inside_angles && !(right.angle && right.text == ">");
    }
    if (right.angle)
    {
        return ctx.settings.space_inside_angles && !(left.angle && one_of(left.text, {"<", ">", ">>"}));
    }
    return {};
}

std::optional<bool> spaced_angles(const LayoutContext& ctx, std::size_t index)
{
    const auto& left = ctx.parts[index - 1];
    const auto& right = ctx.parts[index];
    if (right.angle && right.text == "<")
    {
        return left.text
            == "template" ? ctx.settings.space_after_template_keyword : ctx.settings.space_before_template_brackets;
    }
    if (const auto interior = spaced_angle_interior(ctx, left, right))
    {
        return *interior;
    }
    if (left.text == "operator" && right.token.kind == Kind::punctuation)
    {
        return false;
    }
    return {};
}

std::optional<bool> spaced_initializer_braces(const LayoutContext& ctx, const Part& left, const Part& right)
{
    if (left.text == "{" && left.scope == Scope::initializer)
    {
        return ctx.settings.space_inside_braced_initializers && right.text != "}";
    }
    if (right.text == "}" && right.scope == Scope::initializer)
    {
        return ctx.settings.space_inside_braced_initializers && left.text != "{";
    }
    if (right.text == "{" && right.scope == Scope::initializer)
    {
        return one_of(left.text, {"=", "return", "co_return", ","});
    }
    return {};
}

std::optional<bool> spaced_initializer_delims(const LayoutContext& ctx, std::size_t index)
{
    const auto& left = ctx.parts[index - 1];
    const auto& right = ctx.parts[index];
    if (left.text == "}" && left.scope == Scope::initializer && right.text == "{")
    {
        return true;
    }
    if (const auto init_brace = spaced_initializer_braces(ctx, left, right))
    {
        return *init_brace;
    }
    if (right.text == "(" && left.angle && left.text != "<")
    {
        return ctx.settings.space_before_function;
    }
    return {};
}

std::optional<bool> spaced_square_brackets(const LayoutContext& ctx, std::size_t index)
{
    const auto a = ctx.parts[index - 1].text;
    const auto b = ctx.parts[index].text;
    if (b == "]" && a != "[" && a != "]" && part_text(ctx.parts, index + 1) != "]")
    {
        return ctx.settings.space_inside_brackets;
    }
    if (a == "[" && b != "]" && b != "[" && index >= 2 && part_text(ctx.parts, index - 2) != "[")
    {
        return ctx.settings.space_inside_brackets;
    }
    return {};
}

std::optional<bool> spaced_brackets_and_parens(const LayoutContext& ctx, std::size_t index)
{
    if (const auto bracket = spaced_square_brackets(ctx, index))
    {
        return *bracket;
    }
    const auto a = ctx.parts[index - 1].text;
    const auto b = ctx.parts[index].text;
    if (one_of(b, {",", ";", "]", ".", "->", "::", ".*", "->*"}) || one_of(a, {"[", ".", "->", "::", ".*", "->*"}))
    {
        return false;
    }
    if (a == "(" || b == ")")
    {
        return ctx.settings.space_inside_parentheses && !(a == "(" && b == ")");
    }
    if (a == ",")
    {
        return ctx.settings.space_after_comma;
    }
    return {};
}

std::optional<bool> spaced_declarators(const Settings& settings, const Part& left, const Part& right)
{
    if (left.role == Role::declarator && right.role == Role::declarator)
    {
        return false;
    }
    if (right.role == Role::declarator)
    {
        return (right.text == "*" ? settings.pointer_alignment : settings.reference_alignment) != PointerAlign::type;
    }
    if (left.role == Role::declarator)
    {
        return (left.text == "*" ? settings.pointer_alignment : settings.reference_alignment) != PointerAlign::name;
    }
    return {};
}

std::optional<bool> spaced_operators(const LayoutContext& ctx, std::size_t index)
{
    const auto& left = ctx.parts[index - 1];
    const auto& right = ctx.parts[index];
    if (const auto decl = spaced_declarators(ctx.settings, left, right))
    {
        return *decl;
    }
    if (right.text == ":" && right.inheritance_colon)
    {
        return ctx.settings.space_before_inheritance_colon;
    }
    if (left.role == Role::binary || right.role == Role::binary)
    {
        return ctx.settings.space_binary;
    }
    if (left.cast)
    {
        return ctx.settings.space_after_cast;
    }
    if (left.role == Role::prefix)
    {
        return ctx.settings.space_after_unary_operators && !one_of(left.text, {"++", "--"});
    }
    if (right.role == Role::postfix)
    {
        return false;
    }
    return {};
}

bool spaced_open_paren(const LayoutContext& ctx, std::size_t index, std::string_view a)
{
    const bool cpp_if_constexpr = ctx.language == Language::cpp && a == "constexpr" && index >= 2
        && part_text(ctx.parts, index - 2) == "if";
    if (control(a) || cpp_if_constexpr)
    {
        return ctx.settings.space_before_control;
    }
    if (one_of(a, {"return", "throw", "co_return"}))
    {
        return true;
    }
    return ctx.settings.space_before_function;
}

bool spaced_open_call_or_attr(const LayoutContext& ctx, std::size_t index)
{
    const auto a = ctx.parts[index - 1].text;
    const auto b = ctx.parts[index].text;
    if (b == "(")
    {
        return spaced_open_paren(ctx, index, a);
    }
    if (b == "[")
    {
        return one_of(a, {"auto", "return", "co_return", ";"}) || (part_text(ctx.parts, index + 1) == "[" && a != "[");
    }
    return true;
}
}
bool spaced(const LayoutContext& ctx, std::size_t index)
{
    if (const auto result = spaced_scope_or_operator(ctx, index))
    {
        return *result;
    }
    if (const auto result = spaced_angles(ctx, index))
    {
        return *result;
    }
    if (const auto result = spaced_initializer_delims(ctx, index))
    {
        return *result;
    }
    if (const auto result = spaced_brackets_and_parens(ctx, index))
    {
        return *result;
    }
    if (const auto result = spaced_operators(ctx, index))
    {
        return *result;
    }
    return spaced_open_call_or_attr(ctx, index);
}
}
