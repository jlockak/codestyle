#include "core/syntax/BraceScope.h"

#include <optional>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
std::size_t skip_trailing_attributes(const LayoutContext& ctx, std::size_t prior)
{
    while (prior != missing && part_text(ctx.parts, prior) == "]")
    {
        const auto capture = ctx.parts[prior].match;
        if (capture == missing || capture + 1 >= prior || part_text(ctx.parts, capture + 1) != "[" || ctx.parts[capture
            + 1].match != prior - 1)
        {
            break;
        }
        prior = previous_code(ctx.parts, capture);
    }
    return prior;
}

bool is_extern_cpp_namespace(const LayoutContext& ctx, std::size_t i, std::size_t prior, std::string_view previous)
{
    return ctx.language == Language::cpp && prior != missing && ctx.parts[prior].token.kind == Kind::literal
        && part_text(ctx.parts, previous_code(ctx.parts, prior)) == "extern" && (previous == "\"C++\"" || i + 1
        >= ctx.parts.size() || ctx.parts[i + 1].token.kind != Kind::directive);
}

bool is_template_initializer_prefix(
    const LayoutContext& ctx,
    std::size_t i,
    std::size_t prior,
    std::string_view previous
)
{
    if (ctx.language != Language::cpp || !one_of(previous, {">", ">>"})
        || !one_of(part_text(ctx.parts, ctx.parts[i].parent), {"(", "["}))
    {
        return false;
    }
    const auto angle = angle_opener(ctx.parts, prior);
    const auto name = angle == missing ? missing : previous_code(ctx.parts, angle);
    return name != missing && ctx.parts[name].token.kind == Kind::identifier;
}

bool is_control_brace_prefix(const LayoutContext& ctx, std::size_t prior, std::string_view previous)
{
    if ((previous == ":" && ctx.parts[prior].label) || one_of(previous, {"else", "do", "try", "__try", "__finally"}))
    {
        return true;
    }
    const auto ctrl = previous == ")" ? control_head(ctx.parts, ctx.language, prior) : missing;
    return ctrl != missing && control(part_text(ctx.parts, ctrl));
}

bool is_decltype_initializer_prefix(const LayoutContext& ctx, std::size_t prior, std::string_view head)
{
    if (ctx.language != Language::cpp || !one_of(head, {"decltype", "typeof", "__typeof__", "__typeof"}))
    {
        return false;
    }
    const auto owner = previous_code(ctx.parts, previous_code(ctx.parts, ctx.parts[prior].match));
    return part_text(ctx.parts, owner) != "->";
}

bool is_initializer_brace_prefix(
    const LayoutContext& ctx,
    std::size_t i,
    std::size_t prior,
    std::string_view previous,
    std::string_view head
)
{
    if (is_decltype_initializer_prefix(ctx, prior, head) || is_template_initializer_prefix(ctx, i, prior, previous))
    {
        return true;
    }
    const bool in_requires_stmt = ctx.parts[i].parent != missing && ctx.parts[ctx.parts[i].parent].scope
        == Scope::requires_body && one_of(previous, {"{", ";"});
    return (previous == "{" && ctx.parts[prior].scope == Scope::initializer) || in_requires_stmt
        || one_of(previous, {"=", ",", "(", "[", "return", "co_return", "?", ":"});
}

std::optional<Scope> immediate_brace_scope(
    const LayoutContext& ctx,
    std::size_t i,
    std::size_t prior,
    std::string_view previous,
    std::string_view head
)
{
    if (is_extern_cpp_namespace(ctx, i, prior, previous))
    {
        return Scope::namespc;
    }
    if (is_control_brace_prefix(ctx, prior, previous))
    {
        return Scope::control;
    }
    if (is_initializer_brace_prefix(ctx, i, prior, previous, head))
    {
        return Scope::initializer;
    }
    if (previous == "requires" || head == "requires")
    {
        return Scope::requires_body;
    }
    return {};
}
struct BraceScan
{
    bool assignment = false;
    bool parameters = false;
    bool constructor_colon = false;
    Scope type = Scope::none;
    std::optional<Scope> forced;
};

enum class BraceStep
{
    next, stop, jump
};
bool is_initializer_list_comma(const LayoutContext& ctx, std::size_t open_idx, std::string_view value)
{
    const auto parent = ctx.parts[open_idx].parent;
    if (value != ",")
    {
        return false;
    }
    return one_of(part_text(ctx.parts, parent), {"(", "["}) || (parent != missing && ctx.parts[parent].scope
        == Scope::initializer);
}

bool is_assignment_stop_token(std::string_view value, bool parameters)
{
    return one_of(value, {"return", "co_return", "?"}) || (value == "throw" && !parameters);
}

std::optional<BraceStep> step_brace_terminator(
    const LayoutContext& ctx,
    std::size_t open_idx,
    std::size_t j,
    std::string_view value,
    BraceScan& scan
)
{
    if (j == ctx.parts[open_idx].parent || one_of(value, {";", "{"}))
    {
        if (value == "{" && ctx.parts[j].scope == Scope::initializer)
        {
            scan.assignment = true;
        }
        return BraceStep::stop;
    }
    if (is_initializer_list_comma(ctx, open_idx, value))
    {
        scan.assignment = true;
        return BraceStep::stop;
    }
    if (value == "}" && ctx.parts[j].scope != Scope::initializer && ctx.parts[j].scope != Scope::requires_body)
    {
        return BraceStep::stop;
    }
    if (is_assignment_stop_token(value, scan.parameters))
    {
        scan.assignment = true;
        return BraceStep::stop;
    }
    return {};
}

std::optional<BraceStep> step_brace_bracket_or_angle(
    const LayoutContext& ctx,
    std::size_t& j,
    std::string_view value,
    BraceScan& scan
)
{
    if (value == "]")
    {
        const auto capture = ctx.parts[j].match;
        if (capture != missing && capture + 1 < j && part_text(ctx.parts, capture + 1) == "[" && ctx.parts[capture
            + 1].match == j - 1)
        {
            j = capture;
            return BraceStep::jump;
        }
        const auto before = part_text(ctx.parts, previous_code(ctx.parts, capture));
        if (one_of(before, {"=", "(", "return", ",", "{", ";", "", "&&", "||", "?", ":", "!"}))
        {
            scan.forced = Scope::lambda;
            return BraceStep::stop;
        }
    }
    if (one_of(value, {">", ">>"}))
    {
        if (const auto angle = angle_opener(ctx.parts, j); angle != missing)
        {
            if (part_text(ctx.parts, previous_code(ctx.parts, angle)) == "template")
            {
                return BraceStep::stop;
            }
            j = angle;
            return BraceStep::jump;
        }
    }
    return {};
}

void update_scan_traits(const LayoutContext& ctx, std::size_t j, std::string_view value, BraceScan& scan)
{
    if (value == ":" && !ctx.parts[j].label)
    {
        scan.constructor_colon = true;
    }
    if (value == "=" && part_text(ctx.parts, previous_code(ctx.parts, j)) != "operator")
    {
        scan.assignment = true;
    }
    if (value == ")")
    {
        scan.parameters = true;
    }
    if (value == "enum")
    {
        scan.type = Scope::enumeration;
    }
    else if (scan.type == Scope::none && one_of(value, {"struct", "class", "union"}))
    {
        scan.type = Scope::type;
    }
}

BraceStep step_brace_ancestor(const LayoutContext& ctx, std::size_t open_idx, std::size_t& j, BraceScan& scan)
{
    const auto value = part_text(ctx.parts, j);
    if (const auto term = step_brace_terminator(ctx, open_idx, j, value, scan))
    {
        return *term;
    }
    if (const auto jump = step_brace_bracket_or_angle(ctx, j, value, scan))
    {
        return *jump;
    }
    if (value == "namespace")
    {
        scan.forced = Scope::namespc;
        return BraceStep::stop;
    }
    update_scan_traits(ctx, j, value, scan);
    if (one_of(value, {")", "]", "}"}) && ctx.parts[j].match != missing)
    {
        j = ctx.parts[j].match;
    }
    return BraceStep::next;
}

bool is_c_compound_literal_prefix(
    const LayoutContext& ctx,
    std::size_t prior,
    std::string_view previous,
    std::string_view head
)
{
    return ctx.language == Language::c && previous == ")" && type_word(part_text(ctx.parts, ctx.parts[prior].match + 1))
        && one_of(head, {"return", "=", "(", ",", "[", "{", ":"});
}

bool is_cpp_template_initializer_suffix(const LayoutContext& ctx, std::size_t prior, std::string_view previous)
{
    if (ctx.language != Language::cpp || !one_of(previous, {">", ">>"}))
    {
        return false;
    }
    const auto angle = angle_opener(ctx.parts, prior);
    const auto name = angle == missing ? missing : previous_code(ctx.parts, angle);
    return name != missing && ctx.parts[name].token.kind == Kind::identifier && part_text(ctx.parts, name)
        != "template";
}

bool is_scanned_initializer_brace(bool prior_id, std::string_view previous, const BraceScan& scan)
{
    return (scan.assignment && (prior_id || one_of(previous, {">", ">>"}))) || (scan.constructor_colon && prior_id
        && scan.parameters);
}

bool is_scanned_function_brace(bool prior_id, std::string_view previous, const BraceScan& scan)
{
    if (!scan.parameters || scan.assignment)
    {
        return false;
    }
    return prior_id || previous == ")"
        || one_of(previous, {"const", "noexcept", "override", "final", "&", "&&", "try", ">", ">>"});
}

std::optional<Scope> resolve_early_scanned_scope(
    const LayoutContext& ctx,
    std::size_t prior,
    std::string_view previous,
    std::string_view head,
    const BraceScan& scan
)
{
    if (scan.forced)
    {
        return *scan.forced;
    }
    if (is_c_compound_literal_prefix(ctx, prior, previous, head))
    {
        return Scope::initializer;
    }
    if (scan.constructor_colon && previous == "}" && ctx.parts[prior].scope == Scope::initializer)
    {
        return Scope::function;
    }
    return {};
}

Scope resolve_fallback_brace_scope(std::size_t parent, std::string_view previous, bool prior_id)
{
    if (one_of(previous, {"{", ";", "}", ""}))
    {
        return parent == missing ? Scope::none : Scope::control;
    }
    return (prior_id || previous == "]") ? Scope::initializer : Scope::none;
}

Scope resolve_scanned_brace_scope(
    const LayoutContext& ctx,
    std::size_t i,
    std::size_t prior,
    std::string_view previous,
    std::string_view head,
    const BraceScan& scan
)
{
    if (const auto early = resolve_early_scanned_scope(ctx, prior, previous, head, scan))
    {
        return *early;
    }
    const bool prior_id = prior != missing && ctx.parts[prior].token.kind == Kind::identifier;
    if (is_scanned_initializer_brace(prior_id, previous, scan)
        || is_cpp_template_initializer_suffix(ctx, prior, previous))
    {
        return Scope::initializer;
    }
    if (is_scanned_function_brace(prior_id, previous, scan))
    {
        return Scope::function;
    }
    if (scan.type != Scope::none)
    {
        return scan.type;
    }
    return resolve_fallback_brace_scope(ctx.parts[i].parent, previous, prior_id);
}
}
Scope brace_scope(const LayoutContext& ctx, std::size_t i, std::size_t prior)
{
    prior = skip_trailing_attributes(ctx, prior);
    const auto previous = part_text(ctx.parts, prior);
    const auto head = previous == ")" ? part_text(ctx.parts, previous_code(ctx.parts, ctx.parts[prior].match)) : ""sv;
    if (const auto immediate = immediate_brace_scope(ctx, i, prior, previous, head))
    {
        return *immediate;
    }
    BraceScan scan;
    scan.parameters = previous == ")";
    for (auto j = prior; j != missing; j = previous_code(ctx.parts, j))
    {
        if (step_brace_ancestor(ctx, i, j, scan) == BraceStep::stop)
        {
            break;
        }
    }
    return resolve_scanned_brace_scope(ctx, i, prior, previous, head, scan);
}
}
