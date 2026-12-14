#include "core/syntax/LayoutAnnotate.h"
#include "core/syntax/BraceScope.h"
#include "core/syntax/MacroAnalysis.h"

#include "core/syntax/PreprocessorScope.h"
#include "core/syntax/TypeRoleAnalysis.h"

#include "core/syntax/TemplateAngles.h"
#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace cstyle::detail
{
namespace
{
bool is_stmt_macro_closing_call(const LayoutContext& ctx, std::size_t prior, std::string_view previous)
{
    if (previous != ")" || ctx.parts[prior].match == missing)
    {
        return false;
    }
    const auto name = previous_code(ctx.parts, ctx.parts[prior].match);
    return name != missing && std::find(ctx.stmt_macros.begin(), ctx.stmt_macros.end(), part_text(ctx.parts, name))
        != ctx.stmt_macros.end();
}

bool incomplete_before_closing_brace(
    const LayoutContext& ctx,
    std::size_t start,
    std::size_t prior,
    std::string_view previous,
    Scope scope
)
{
    if (!block(scope) || scope == Scope::enumeration || prior <= start || prior == missing)
    {
        return false;
    }
    if (is_stmt_macro_closing_call(ctx, prior, previous))
    {
        return false;
    }
    return !one_of(previous, {";", "{", "}"}) || (previous == "}" && ctx.parts[prior].scope == Scope::initializer);
}

std::string_view handle_closing_delimiter(
    LayoutContext
        & ctx,
    std::size_t i,
    std::size_t prior,
    std::string_view previous,
    std::vector<std::size_t>& stack,
    unsigned& depth
)
{
    auto& part = ctx.parts[i];
    const auto current = part.text;
    const auto open = current == ")" ? "(" : current == "]" ? "[" : "{";
    if (stack.empty() || part_text(ctx.parts, stack.back()) != open)
    {
        return "mismatched closing delimiter";
    }
    const auto start = stack.back();
    part.match = start;
    ctx.parts[start].match = i;
    part.scope = ctx.parts[start].scope;
    part.parent = ctx.parts[start].parent;
    stack.pop_back();
    if (current != "}")
    {
        return {};
    }
    depth -= scope_indent(ctx.settings, ctx.parts[start]);
    if (ctx.parts[start].active_case && ctx.settings.indent_case_contents)
    {
        --depth;
    }
    part.indent = depth;
    if (incomplete_before_closing_brace(ctx, start, prior, previous, part.scope))
    {
        return "incomplete statement before closing brace";
    }
    return {};
}

bool mark_access_label_colon(LayoutContext& ctx, std::size_t j, std::size_t prior, Part& part, const Part& owner)
{
    if (j != prior || owner.scope != Scope::type
        || !one_of(part_text(ctx.parts, j), {"public", "private", "protected"}))
    {
        return false;
    }
    part.label = true;
    if (!ctx.settings.indent_access)
    {
        --ctx.parts[j].indent;
    }
    return true;
}

void mark_case_or_access_colon(LayoutContext& ctx, std::size_t i, std::size_t prior, unsigned& depth)
{
    auto& part = ctx.parts[i];
    auto& owner = ctx.parts[part.parent];
    for (auto j = prior; j != missing && ctx.parts[j].parent == part.parent; j = previous_code(ctx.parts, j))
    {
        if (one_of(part_text(ctx.parts, j), {";", "{", "}", ":", "?"}))
        {
            return;
        }
        if (owner.switch_scope && one_of(part_text(ctx.parts, j), {"case", "default"}))
        {
            part.label = true;
            owner.active_case = true;
            if (ctx.settings.indent_case_contents)
            {
                ++depth;
            }
            return;
        }
        if (mark_access_label_colon(ctx, j, prior, part, owner))
        {
            return;
        }
    }
}

void handle_switch_or_access_label(LayoutContext& ctx, std::size_t i, std::size_t prior, unsigned& depth)
{
    auto& part = ctx.parts[i];
    if (part.parent == missing || part_text(ctx.parts, part.parent) != "{")
    {
        return;
    }
    auto& owner = ctx.parts[part.parent];
    if (owner.switch_scope && one_of(part.text, {"case", "default"}))
    {
        if (owner.active_case && ctx.settings.indent_case_contents)
        {
            --depth;
        }
        owner.active_case = false;
        part.indent = depth;
    }
    if (part.text == ":" && (owner.switch_scope || owner.scope == Scope::type))
    {
        mark_case_or_access_colon(ctx, i, prior, depth);
    }
}

std::string_view open_delimiter(
    LayoutContext & ctx,
    std::size_t i,
    std::size_t prior,
    std::vector<std::size_t>& stack,
    unsigned& depth
)
{
    auto& part = ctx.parts[i];
    if (part.text == "{")
    {
        part.scope = brace_scope(ctx, i, prior);
        if (part.scope == Scope::none)
        {
            return "unclassified opening brace";
        }
        const auto head = previous_code(ctx.parts, ctx.parts[prior].match);
        part.switch_scope = part_text(ctx.parts, prior) == ")" && part_text(ctx.parts, head) == "switch";
        depth += scope_indent(ctx.settings, part);
    }
    stack.push_back(i);
    return {};
}

std::string_view unsupported_token_error(const Part& part, std::string_view current)
{
    if (part.token.kind == Kind::block_comment && has_line(current) && (current.find("\\\n") != current.npos
        || current.find("\\\r") != current.npos))
    {
        return "escaped newline in block comment is unsupported";
    }
    if (one_of(current, {"#", "##", "%:", "%:%:", "<%", "%>", "<:", ":>"}))
    {
        return "unsupported preprocessing token or alternate delimiter";
    }
    return {};
}

std::string_view scan_code_token(
    LayoutContext
        & ctx,
    std::size_t i,
    std::size_t prior,
    std::string_view previous,
    std::vector<std::size_t>& stack,
    unsigned& depth
)
{
    const auto current = ctx.parts[i].text;
    if (current == "__LINE__" || current == "__builtin_LINE")
    {
        ctx.line_sensitive = true;
    }
    if (const auto err = unsupported_token_error(ctx.parts[i], current); !err.empty())
    {
        return err;
    }
    if (one_of(current, {"(", "[", "{"}))
    {
        if (const auto err = open_delimiter(ctx, i, prior, stack, depth); !err.empty())
        {
            return err;
        }
    }
    else if (one_of(current, {")", "]", "}"}))
    {
        if (const auto err = handle_closing_delimiter(ctx, i, prior, previous, stack, depth); !err.empty())
        {
            return err;
        }
    }
    handle_switch_or_access_label(ctx, i, prior, depth);
    return {};
}

std::string_view cstyle_marker_text(const LayoutContext& ctx, const Part& part)
{
    if (part.token.kind != Kind::line_comment || !is_line_marker(ctx.source, part))
    {
        return {};
    }
    const auto text = part.text.substr(0, part.text.find_last_not_of(" \t") + 1);
    return one_of(text, {"// cstyle:off", "// cstyle:on"}) ? text : std::string_view{};
}

std::string_view scan_part_step(
    LayoutContext & ctx,
    std::size_t i,
    std::vector<Branch>& branches,
    std::vector<std::size_t>& stack,
    unsigned& depth
)
{
    auto& part = ctx.parts[i];
    const auto current = part.text;
    const auto prior = previous_code(ctx.parts, i);
    const auto previous = part_text(ctx.parts, prior);
    part.parent = stack.empty() ? missing : stack.back();
    part.indent = depth;
    part.frozen = ctx.first_off != missing;
    part.excluded = part.frozen;
    if (part.linkage_token)
    {
        part.frozen = true;
        part.excluded = true;
        if (current == "}" && ctx.parts[part.linkage_mate].parent != part.parent)
        {
            return "conditional linkage wrapper crosses a delimiter scope";
        }
        return {};
    }
    if (part.token.kind == Kind::invalid || part.token.kind == Kind::splice)
    {
        return "invalid token or unsupported escaped newline";
    }
    if (const auto marker_text = cstyle_marker_text(ctx, part); !marker_text.empty())
    {
        return handle_off_on_marker(ctx, i, marker_text, previous, stack);
    }
    if (part.token.kind == Kind::directive)
    {
        return handle_directive_token(ctx, i, branches, stack, depth);
    }
    return scan_code_token(ctx, i, prior, previous, stack, depth);
}

std::string_view validate_end_of_scan(
    LayoutContext & ctx,
    const std::vector<Branch>& branches,
    const std::vector<std::size_t>& stack
)
{
    if (!branches.empty())
    {
        return "unterminated conditional preprocessing";
    }
    if (ctx.first_off != missing)
    {
        ctx.error = ctx.parts[ctx.first_off].token.begin;
        return "unmatched cstyle:off marker";
    }
    if (!stack.empty())
    {
        ctx.error = ctx.parts[stack.back()].token.begin;
        return "unclosed delimiter";
    }
    const auto last = previous_code(ctx.parts, ctx.parts.size());
    if (last != missing && !ctx.parts[last].frozen && (part_text(ctx.parts, last) != ";" && (part_text(ctx.parts, last)
        != "}" || (ctx.parts[last].scope != Scope::function && ctx.parts[last].scope != Scope::namespc))))
    {
        ctx.error = ctx.parts[last].token.begin;
        return "incomplete statement at end of file";
    }
    return {};
}

std::string_view scan_structural_pass(LayoutContext & ctx)
{
    std::vector<std::size_t> stack;
    std::vector<Branch> branches;
    unsigned depth = 0;
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (const auto err = scan_part_step(ctx, i, branches, stack, depth); !err.empty())
        {
            ctx.error = ctx.parts[i].token.begin;
            return err;
        }
    }
    return validate_end_of_scan(ctx, branches, stack);
}

bool stops_definition_scan(const LayoutContext& ctx, std::size_t j, std::string_view value)
{
    const auto& part = ctx.parts[j];
    if (comment(part) || part.token.kind == Kind::directive || part.token.kind == Kind::bom
        || one_of(value, {";", "{"}))
    {
        return true;
    }
    return value == "}" && part.scope != Scope::initializer && part.scope != Scope::requires_body;
}

std::size_t find_definition_start(const LayoutContext& ctx, std::size_t index)
{
    auto start = index;
    for (auto j = index; j > 0;)
    {
        --j;
        const auto value = part_text(ctx.parts, j);
        if (stops_definition_scan(ctx, j, value))
        {
            break;
        }
        if (one_of(value, {")", "]", "}"}) && ctx.parts[j].match != missing)
        {
            j = ctx.parts[j].match;
        }
        start = j;
    }
    return start;
}

void mark_definitions(LayoutContext& ctx)
{
    for (std::size_t index = 0; index < ctx.parts.size(); ++index)
    {
        const auto& part = ctx.parts[index];
        if (part.linkage_token || part.text != "{" || (part.scope != Scope::function && part.scope != Scope::type
            && part.scope != Scope::enumeration))
        {
            continue;
        }
        const auto kind = part.scope == Scope::function ? Definition::function : Definition::type;
        auto end = part.match;
        if (kind == Definition::type)
        {
            if (part_text(ctx.parts, end + 1) != ";")
            {
                continue;
            }
            ++end;
        }
        ctx.parts[find_definition_start(ctx, index)].definition_start = kind;
        ctx.parts[end].definition_end = kind;
    }
}

void propagate_unbraced_indent(LayoutContext& ctx, std::size_t start)
{
    for (auto j = start; j < ctx.parts.size(); ++j)
    {
        if (ctx.parts[j].token.kind == Kind::directive || part_text(ctx.parts, j) == "}")
        {
            return;
        }
        ++ctx.parts[j].indent;
        if (ctx.parts[j].parent == ctx.parts[start].parent && part_text(ctx.parts, j) == ";")
        {
            return;
        }
        if (part_text(ctx.parts, j) == "{" && ctx.parts[j].match != missing)
        {
            const auto close = ctx.parts[j].match;
            for (++j; j <= close; ++j)
            {
                ++ctx.parts[j].indent;
            }
            return;
        }
    }
}

bool is_control_header_end(const LayoutContext& ctx, std::size_t i, std::string_view current)
{
    if (one_of(current, {"else", "do"}))
    {
        return true;
    }
    const auto head = current == ")" ? control_head(ctx.parts, ctx.language, i) : missing;
    return head != missing && control(part_text(ctx.parts, head));
}

bool is_unbraced_body_start(const LayoutContext& ctx, std::size_t start, std::string_view current)
{
    if (start >= ctx.parts.size() || comment(ctx.parts[start]) || ctx.parts[start].token.kind == Kind::directive)
    {
        return false;
    }
    const auto next = part_text(ctx.parts, start);
    return !one_of(next, {"{", ";", "}", "else"}) && !(current == "else" && next == "if");
}

void mark_unbraced(LayoutContext& ctx)
{
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        const auto current = part_text(ctx.parts, i);
        if (!is_control_header_end(ctx, i, current))
        {
            continue;
        }
        const auto start = i + 1;
        if (!is_unbraced_body_start(ctx, start, current))
        {
            continue;
        }
        ctx.parts[start].unbraced = true;
        propagate_unbraced_indent(ctx, start);
    }
}
}
std::string_view annotate_syntax(LayoutContext & ctx)
{
    mark_linkage_wrappers(ctx);
    collect_macros(ctx);
    mark_paired_macros(ctx);
    if (const auto err = scan_structural_pass(ctx); !err.empty())
    {
        return err;
    }
    mark_definitions(ctx);
    collect_declared_type_names(ctx);
    mark_angles(ctx);
    collect_template_type_names(ctx);
    mark_unbraced(ctx);
    mark_roles(ctx);
    freeze_macro_invocations(ctx);
    mark_inheritance_colons(ctx);
    if (const auto incomplete = incomplete_expression(ctx); incomplete != missing)
    {
        ctx.error = ctx.parts[incomplete].token.begin;
        return "incomplete expression";
    }
    return {};
}
}
