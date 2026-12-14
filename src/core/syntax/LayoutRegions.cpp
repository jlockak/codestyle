#include "core/syntax/LayoutRegions.h"

#include "core/model/LayoutPolicy.h"
#include "core/model/LayoutSpacing.h"

#include <algorithm>
#include <vector>

namespace cstyle::detail
{
namespace
{
bool advance_header_nested_delim(const LayoutContext& ctx, std::size_t& j, std::string_view current, bool& abort_scan)
{
    if (one_of(current, {")", "]", "}"}) && ctx.parts[j].match != missing)
    {
        if (current == "}" && ctx.parts[j].scope != Scope::initializer)
        {
            abort_scan = true;
            return true;
        }
        j = ctx.parts[j].match;
        return true;
    }
    if (ctx.parts[j].angle && one_of(current, {">", ">>"}))
    {
        if (const auto open = angle_opener(ctx.parts, j); open != missing)
        {
            j = open;
        }
        return true;
    }
    return false;
}

std::size_t find_header_colon(const LayoutContext& ctx, std::size_t brace_idx)
{
    for (auto j = previous_code(ctx.parts, brace_idx); j != missing && ctx.parts[j].parent
        == ctx.parts[brace_idx].parent; j = previous_code(ctx.parts, j))
    {
        const auto current = part_text(ctx.parts, j);
        if (one_of(current, {";", "{"}) || ctx.parts[j].template_head)
        {
            return missing;
        }
        if (current == ":" && !ctx.parts[j].label)
        {
            return j;
        }
        bool abort_scan = false;
        if (advance_header_nested_delim(ctx, j, current, abort_scan) && abort_scan)
        {
            return missing;
        }
    }
    return missing;
}

bool is_compact_disallowed_token(const LayoutContext& ctx, std::size_t j, std::size_t close)
{
    const auto& part = ctx.parts[j];
    if (part.frozen || comment(part) || has_line(part.text) || part.token.kind == Kind::directive || control(part.text))
    {
        return true;
    }
    return one_of(part.text, {"else", "try", "do", "{", "}"}) || (part.text == ";" && j != close - 1)
        || expression_policy(ctx, j) == Wrap::always;
}

bool is_compact_token_allowed(const LayoutContext& ctx, std::size_t j, std::size_t close)
{
    if (is_compact_disallowed_token(ctx, j, close))
    {
        return false;
    }
    const auto& group = ctx.classified_lists[j];
    if (!group)
    {
        return true;
    }
    const auto limit = max_inline_items(ctx.settings, group->kind);
    return list_policy(ctx.settings, group->kind) != Wrap::always && (limit == 0 || group->item_starts.size() <= limit);
}

std::size_t compact_signature_prefix_width(const LayoutContext& ctx, std::size_t open_idx, std::size_t width)
{
    for (auto j = previous_code(ctx.parts, open_idx); j != missing; j = previous_code(ctx.parts, j))
    {
        if (one_of(part_text(ctx.parts, j), {";", "{", "}"}) || ctx.parts[j].template_head)
        {
            break;
        }
        width += part_text(ctx.parts, j).size() + 1;
        if (width > ctx.settings.max_line_length)
        {
            break;
        }
    }
    return width;
}

bool fits_compact_body(const LayoutContext& ctx, std::size_t open_idx, std::size_t close)
{
    const auto& open = ctx.parts[open_idx];
    const bool function = open.scope == Scope::function;
    auto width = indent_width(ctx.settings, open) + (close == open_idx + 1 ? 2 : 4);
    if (function ? !ctx.settings.break_functions : !ctx.settings.break_lambdas)
    {
        width = compact_signature_prefix_width(ctx, open_idx, width);
    }
    for (auto j = open_idx + 1; j < close; ++j)
    {
        if (!is_compact_token_allowed(ctx, j, close))
        {
            return false;
        }
        const auto& part = ctx.parts[j];
        width += part.text.size() + (j != open_idx + 1 && (spaced(ctx, j) || would_join(
            ctx.language,
            ctx.parts[j - 1],
            part
        )));
    }
    return width <= ctx.settings.max_line_length;
}

bool compact_body_setting_enabled(const Settings& s, bool function, bool empty)
{
    if (function)
    {
        return empty ? s.compact_empty_functions : s.compact_single_statement_functions;
    }
    return empty ? s.compact_empty_lambdas : s.compact_single_statement_lambdas;
}

bool is_compact_body_eligible(const LayoutContext& ctx, std::size_t i)
{
    const auto& open = ctx.parts[i];
    if (part_text(ctx.parts, i) != "{" || (open.scope != Scope::function && open.scope != Scope::lambda) || open.frozen)
    {
        return false;
    }
    const auto close = open.match;
    if (ctx.parts[close].frozen)
    {
        return false;
    }
    const bool empty = close == i + 1;
    const bool enabled = compact_body_setting_enabled(ctx.settings, open.scope == Scope::function, empty);
    return enabled && (empty || part_text(ctx.parts, close - 1) == ";") && fits_compact_body(ctx, i, close);
}
}
void register_list(LayoutContext& ctx, ListKind kind, std::size_t i, std::size_t close)
{
    if (i + 1 == close || part_text(ctx.parts, close) == ">>")
    {
        return;
    }
    if (std::any_of(ctx.parts.begin() + i, ctx.parts.begin() + close + 1, [](const Part& part)
    {
        return part.frozen || part.token.kind == Kind::directive;
    }))
    {
        return;
    }
    List group{kind, close, {i + 1}};
    for (auto j = i + 1; j < close; ++j)
    {
        if (ctx.parts[j].angle_close != missing)
        {
            j = ctx.parts[j].angle_close;
        }
        else if (one_of(part_text(ctx.parts, j), {"(", "[", "{"}) && ctx.parts[j].match != missing)
        {
            j = ctx.parts[j].match;
        }
        else if (part_text(ctx.parts, j) == "," && j + 1 < close)
        {
            group.item_starts.push_back(j + 1);
        }
    }
    ctx.classified_lists[i] = std::move(group);
}

std::optional<std::pair<ListKind, std::size_t>> header_list_colon(const LayoutContext& ctx, std::size_t i)
{
    const auto scope = ctx.parts[i].scope;
    if (part_text(ctx.parts, i) != "{" || (scope != Scope::function && scope != Scope::type))
    {
        return {};
    }
    const auto kind = scope == Scope::function ? ListKind::constructor_initializers : ListKind::base_classes;
    if (list_policy(ctx.settings, kind) == Wrap::legacy)
    {
        return {};
    }
    const auto colon = find_header_colon(ctx, i);
    return colon == missing ? std::nullopt : std::optional{std::pair{kind, colon}};
}

void mark_header_lists(LayoutContext& ctx)
{
    if (ctx.language != Language::cpp)
    {
        return;
    }
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        const auto found = header_list_colon(ctx, i);
        if (!found)
        {
            continue;
        }
        auto head = previous_code(ctx.parts, found->second);
        while (one_of(part_text(ctx.parts, head), {"const", "noexcept", "try"}))
        {
            head = previous_code(ctx.parts, head);
        }
        if (found->first == ListKind::base_classes || part_text(ctx.parts, head) == ")")
        {
            register_list(ctx, found->first, found->second, i);
        }
    }
}

void mark_compact_bodies(LayoutContext& ctx)
{
    const auto& s = ctx.settings;
    if (!s.compact_empty_functions && !s.compact_single_statement_functions && !s.compact_empty_lambdas
        && !s.compact_single_statement_lambdas)
    {
        return;
    }
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (is_compact_body_eligible(ctx, i))
        {
            auto& open = ctx.parts[i];
            open.compact_brace = ctx.parts[open.match].compact_brace = true;
        }
    }
}

void step_ternary_token(LayoutContext& ctx, std::vector<std::size_t>& questions, std::size_t i)
{
    if (part_text(ctx.parts, i) == ":" && !ctx.parts[i].label && !ctx.parts[i].frozen)
    {
        ctx.parts[questions.back()].ternary_operator = true;
        ctx.parts[i].ternary_operator = true;
        questions.pop_back();
    }
    else if (one_of(part_text(ctx.parts, i), {";", "}"}))
    {
        questions.pop_back();
    }
}

void mark_ternaries(LayoutContext& ctx)
{
    if (ctx.settings.ternary_operators == Wrap::legacy)
    {
        return;
    }
    std::vector<std::size_t> questions;
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (part_text(ctx.parts, i) == "?" && !ctx.parts[i].frozen)
        {
            questions.push_back(i);
        }
        if (!questions.empty() && ctx.parts[questions.back()].parent == ctx.parts[i].parent)
        {
            step_ternary_token(ctx, questions, i);
        }
    }
}
}
