#include "core/syntax/LayoutClassify.h"
#include "core/syntax/LayoutRegions.h"

#include "core/model/LayoutPolicy.h"
#include "core/model/LayoutSpacing.h"

#include <algorithm>
#include <optional>
#include <vector>

namespace cstyle::detail
{
namespace
{
bool constructor_name(const LayoutContext& ctx, std::size_t name, std::size_t parent)
{
    if (part_text(ctx.parts, name - 1) == "::" && part_text(ctx.parts, name - 2) == part_text(ctx.parts, name))
    {
        return true;
    }
    if (parent == missing || ctx.parts[parent].scope != Scope::type)
    {
        return false;
    }
    for (auto j = previous_code(ctx.parts, parent); j != missing; j = previous_code(ctx.parts, j))
    {
        if (one_of(part_text(ctx.parts, j), {";", "{", "}"}))
        {
            break;
        }
        if (one_of(part_text(ctx.parts, j), {"class", "struct", "union"}))
        {
            return part_text(ctx.parts, j + 1) == part_text(ctx.parts, name);
        }
    }
    return false;
}

bool declaration_macro(const LayoutContext& ctx, std::size_t open)
{
    const auto name = previous_code(ctx.parts, open);
    const auto close = ctx.parts[open].match;
    if (name == missing || close == missing || ctx.parts[name].token.kind != Kind::identifier
        || control(part_text(ctx.parts, name)) || type_word(part_text(ctx.parts, name)))
    {
        return false;
    }
    auto next = close + 1;
    while (one_of(part_text(ctx.parts, next), {"*", "&", "&&"}))
    {
        ++next;
    }
    if (next >= ctx.parts.size() || ctx.parts[next].token.kind != Kind::identifier)
    {
        return false;
    }
    return one_of(part_text(ctx.parts, next + 1), {"(", ";", "[", "="});
}
enum class DeclTokenAction
{
    stop_ok, stop_fail, cont, mark_type
};
DeclTokenAction classify_decl_op_or_delim(
    const LayoutContext& ctx,
    std::size_t& j,
    std::string_view current,
    bool& has_type
)
{
    if (one_of(current, {"return", "co_return", "throw", "new", "delete", "case", "else", "do"}))
    {
        return DeclTokenAction::stop_fail;
    }
    if (ctx.parts[j].role == Role::binary || ctx.parts[j].role == Role::prefix)
    {
        has_type = current == "*" && j > 0 && part_text(ctx.parts, previous_code(ctx.parts, j - 1)) == "typedef";
        return has_type ? DeclTokenAction::stop_ok : DeclTokenAction::stop_fail;
    }
    if (ctx.parts[j].angle || one_of(current, {"*", "&", "&&", ",", "...", "::"}))
    {
        return DeclTokenAction::cont;
    }
    return ctx.parts[j].token.kind == Kind::identifier ? DeclTokenAction::mark_type : DeclTokenAction::stop_fail;
}

DeclTokenAction classify_decl_prefix_token(const LayoutContext& ctx, std::size_t& j, bool& has_type)
{
    const auto current = part_text(ctx.parts, j);
    if (one_of(current, {";", "{", "}", ":"}) || ctx.parts[j].template_head)
    {
        return DeclTokenAction::stop_ok;
    }
    if (current == ")" && ctx.parts[j].match != missing && declaration_macro(ctx, ctx.parts[j].match))
    {
        has_type = true;
        j = ctx.parts[j].match - 1;
        return DeclTokenAction::cont;
    }
    if (current == "]" && ctx.parts[j].match != missing)
    {
        j = ctx.parts[j].match;
        return DeclTokenAction::cont;
    }
    return classify_decl_op_or_delim(ctx, j, current, has_type);
}

bool declaration_prefix(const LayoutContext& ctx, std::size_t name, std::size_t parent)
{
    if (parent != missing && part_text(ctx.parts, parent) != "{")
    {
        return false;
    }
    bool has_type = false;
    for (auto j = previous_code(ctx.parts, name); j != missing && ctx.parts[j].parent
        == parent; j = previous_code(ctx.parts, j))
    {
        const auto action = classify_decl_prefix_token(ctx, j, has_type);
        if (action == DeclTokenAction::stop_ok)
        {
            break;
        }
        if (action == DeclTokenAction::stop_fail)
        {
            return false;
        }
        if (action == DeclTokenAction::mark_type && part_text(ctx.parts, j + 1) != "::")
        {
            has_type = true;
        }
    }
    return has_type;
}

bool is_valid_parameter_lead(const LayoutContext& ctx, std::size_t lead)
{
    const auto first = part_text(ctx.parts, lead);
    if (ctx.parts[lead].token.kind != Kind::identifier && !one_of(first, {"...", "::", "["}))
    {
        return false;
    }
    return type_word(first) || part_text(ctx.parts, lead + 1) != "(" || one_of(
        part_text(ctx.parts, lead + 2),
        {"*", "&", "&&"}
    );
}

std::size_t scan_to_next_parameter(const LayoutContext& ctx, std::size_t lead, std::size_t close)
{
    auto next = lead;
    for (; next < close && part_text(ctx.parts, next) != ","; ++next)
    {
        if (ctx.parts[next].angle_close != missing)
        {
            next = ctx.parts[next].angle_close;
        }
        else if (one_of(part_text(ctx.parts, next), {"(", "[", "{"}) && ctx.parts[next].match != missing)
        {
            next = ctx.parts[next].match;
        }
    }
    return next + 1;
}

std::optional<std::size_t> advance_parameter_item(const LayoutContext& ctx, std::size_t item, std::size_t close)
{
    auto lead = item;
    while (lead < close && comment(ctx.parts[lead]))
    {
        ++lead;
    }
    if (lead == close || !is_valid_parameter_lead(ctx, lead))
    {
        return {};
    }
    return scan_to_next_parameter(ctx, lead, close);
}

bool parameter_leads(const LayoutContext& ctx, std::size_t open, std::size_t close)
{
    for (auto item = open + 1; item < close;)
    {
        const auto next = advance_parameter_item(ctx, item, close);
        if (!next)
        {
            return false;
        }
        item = *next;
    }
    return true;
}

bool is_excluded_paren_head(std::string_view head)
{
    return control(head)
        || one_of(
            head,
            {
                "return",
                "co_return",
                "throw",
                "sizeof",
                "alignof",
                "_Alignof",
                "_Generic",
                "decltype",
                "requires",
                "noexcept",
                "typeid",
                "static_assert",
                "_Static_assert",
                "operator",
                "constexpr",
                "if",
                "switch",
                "for",
                "while"
            }
        );
}

std::optional<ListKind> identifier_paren_kind(
    const LayoutContext& ctx,
    std::size_t open,
    std::size_t close,
    std::size_t name,
    std::size_t parent,
    std::string_view head
)
{
    const auto suffix = part_text(ctx.parts, close + 1);
    if (constructor_name(ctx, name, parent))
    {
        return ListKind::function_parameters;
    }
    if (declaration_prefix(ctx, name, parent)
        && one_of(
            suffix,
            {";", "const", "volatile", "noexcept", "override", "final", "->", "requires", "&", "&&", "=", "{"}
        ))
    {
        return parameter_leads(ctx, open, close) ? std::optional(ListKind::function_parameters) : std::nullopt;
    }
    if (type_word(head))
    {
        return {};
    }
    const bool maybe_macro = std::all_of(head.begin(), head.end(), [](char c)
    {
        return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
    });
    return maybe_macro ? std::nullopt : std::optional(ListKind::call_arguments);
}

std::optional<ListKind> non_identifier_paren_kind(
    const LayoutContext& ctx,
    std::size_t name,
    std::size_t parent,
    std::string_view head,
    bool& handled
)
{
    handled = false;
    if (head == ")" && ctx.parts[name].match != missing)
    {
        const auto declarator = ctx.parts[name].match;
        if (part_text(ctx.parts, declarator + 1) == "*" && declaration_prefix(ctx, declarator, parent))
        {
            handled = true;
            return ListKind::function_parameters;
        }
        if (ctx.parts[name].cast)
        {
            handled = true;
            return {};
        }
    }
    if (head == "]" && ctx.parts[name].match != missing)
    {
        const auto capture_prefix = part_text(ctx.parts, previous_code(ctx.parts, ctx.parts[name].match));
        if (one_of(capture_prefix, {"=", "(", "return", ",", "{", ";", ""}))
        {
            handled = true;
            return ListKind::function_parameters;
        }
    }
    return {};
}

std::optional<ListKind> parenthesis_kind(const LayoutContext& ctx, std::size_t open)
{
    const auto name = previous_code(ctx.parts, open);
    const auto close = ctx.parts[open].match;
    if (name == missing || close == missing)
    {
        return {};
    }
    const auto head = part_text(ctx.parts, name);
    if (is_excluded_paren_head(head))
    {
        return {};
    }
    const auto parent = ctx.parts[open].parent;
    bool handled = false;
    const auto delim_kind = non_identifier_paren_kind(ctx, name, parent, head, handled);
    if (handled)
    {
        return delim_kind;
    }
    if (ctx.parts[name].token.kind == Kind::identifier)
    {
        return identifier_paren_kind(ctx, open, close, name, parent, head);
    }
    if (one_of(head, {")", "]"}) || (ctx.parts[name].angle && one_of(head, {">", ">>"})))
    {
        return ListKind::call_arguments;
    }
    return {};
}

void freeze_declaration_macros(LayoutContext& ctx)
{
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (part_text(ctx.parts, i) != "(" || !declaration_macro(ctx, i))
        {
            continue;
        }
        for (auto j = i; j <= ctx.parts[i].match; ++j)
        {
            ctx.parts[j].frozen = true;
        }
        for (auto j = ctx.parts[i].match + 1; one_of(part_text(ctx.parts, j), {"*", "&", "&&"}); ++j)
        {
            ctx.parts[j].role = Role::declarator;
        }
    }
}

std::size_t skip_stars(const std::vector<Part>& parts, std::size_t idx, int step)
{
    while (part_text(parts, idx) == "*")
    {
        idx = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(idx) + step);
    }
    return idx;
}

bool is_abstract_pointer_param(const LayoutContext& ctx, std::size_t i)
{
    if (part_text(ctx.parts, i) != "*" || ctx.parts[i].role == Role::declarator || ctx.parts[i].frozen)
    {
        return false;
    }
    const auto after = skip_stars(ctx.parts, i + 1, 1);
    const auto parent = ctx.parts[i].parent;
    if (!one_of(part_text(ctx.parts, after), {",", ")"}) || part_text(ctx.parts, parent) != "("
        || parenthesis_kind(ctx, parent) != ListKind::function_parameters)
    {
        return false;
    }
    const auto base = skip_stars(ctx.parts, i - 1, -1);
    return ctx.parts[base].token.kind == Kind::identifier && (base <= parent + 1 || one_of(
        part_text(ctx.parts, base - 1),
        {",", "const", "volatile", "restrict"}
    ));
}

void mark_abstract_parameters(LayoutContext& ctx)
{
    freeze_declaration_macros(ctx);
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (is_abstract_pointer_param(ctx, i))
        {
            ctx.parts[i].role = Role::declarator;
        }
    }
}

bool any_list_wrapping_enabled(const Settings& s)
{
    return s.template_parameters != Wrap::legacy || s.template_arguments != Wrap::legacy || s.function_parameters
        != Wrap::legacy || s.call_arguments != Wrap::legacy || s.constructor_initializers != Wrap::legacy
        || s.base_classes != Wrap::legacy || s.braced_initializers != Wrap::legacy || s.enum_members_one_per_line
        || s.function_parameters_max_inline != 0 || s.call_arguments_max_inline != 0;
}

void classify_brace_list(LayoutContext& ctx, std::size_t i)
{
    if (ctx.parts[i].scope == Scope::enumeration && ctx.settings.enum_members_one_per_line)
    {
        register_list(ctx, ListKind::enum_members, i, ctx.parts[i].match);
    }
    else if (ctx.parts[i].scope == Scope::initializer && ctx.settings.braced_initializers != Wrap::legacy)
    {
        register_list(ctx, ListKind::braced_initializers, i, ctx.parts[i].match);
    }
}

std::optional<ListKind> infer_non_brace_list_kind(const LayoutContext& ctx, std::size_t i, std::size_t angle)
{
    if (angle != missing)
    {
        return part_text(ctx.parts, i - 1) == "template" ? ListKind::template_parameters : ListKind::template_arguments;
    }
    return part_text(ctx.parts, i) == "(" ? parenthesis_kind(ctx, i) : std::nullopt;
}

void classify_lists(LayoutContext& ctx)
{
    ctx.classified_lists.resize(ctx.parts.size());
    if (!any_list_wrapping_enabled(ctx.settings))
    {
        return;
    }
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (part_text(ctx.parts, i) == "{")
        {
            classify_brace_list(ctx, i);
            continue;
        }
        const auto angle = ctx.parts[i].angle_close;
        const auto kind = infer_non_brace_list_kind(ctx, i, angle);
        if (!kind || (list_policy(ctx.settings, *kind) == Wrap::legacy && max_inline_items(ctx.settings, *kind) == 0))
        {
            continue;
        }
        register_list(ctx, *kind, i, angle != missing ? angle : ctx.parts[i].match);
    }
    mark_header_lists(ctx);
}
}
void classify_syntax(LayoutContext& ctx)
{
    mark_abstract_parameters(ctx);
    mark_ternaries(ctx);
    classify_lists(ctx);
    mark_compact_bodies(ctx);
}
}
