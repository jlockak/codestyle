#include "core/syntax/TemplateAngles.h"

#include <algorithm>
#include <vector>

namespace cstyle::detail
{
namespace
{
bool is_template_angle_after_close(const LayoutContext& ctx, std::size_t close_idx, bool type_evidence)
{
    auto after = close_idx + 1;
    while (after < ctx.parts.size() && comment(ctx.parts[after]))
    {
        ++after;
    }
    if (after == ctx.parts.size())
    {
        return false;
    }
    const auto next = part_text(ctx.parts, after);
    return one_of(next, {";", ",", ")", "]", "}", "::", "{"}) || (type_evidence && ctx.parts[after].token.kind
        == Kind::identifier);
}

bool is_template_type_evidence(const LayoutContext& ctx, std::size_t j, std::string_view current)
{
    if (type_word(current) || current == "::")
    {
        return true;
    }
    return current == "&&" && j + 1 < ctx.parts.size()
        && one_of(part_text(ctx.parts, j + 1), {",", ">", ">>", ")", "const", "volatile", "..."});
}

bool is_template_body_breaker(const Part& part, std::string_view current)
{
    return part.token.kind != Kind::directive && !comment(part)
        && one_of(current, {";", "{", "}", ")", "]", "&&", "||", "?", ":"});
}

bool is_nested_template_open(const LayoutContext& ctx, std::size_t j, std::string_view current)
{
    return current == "<" && ctx.parts[j - 1].token.kind == Kind::identifier;
}

bool jump_matched_paren_or_bracket(const LayoutContext& ctx, std::size_t& j, std::string_view current)
{
    if (one_of(current, {"(", "["}) && ctx.parts[j].match != missing)
    {
        j = ctx.parts[j].match;
        return true;
    }
    return false;
}

bool scan_template_candidate_body(const LayoutContext& ctx, std::size_t index)
{
    unsigned depth = 1;
    bool type_evidence = false;
    for (auto j = index + 1; j < ctx.parts.size(); ++j)
    {
        const auto current = part_text(ctx.parts, j);
        if (is_nested_template_open(ctx, j, current))
        {
            ++depth;
        }
        else if (current == ">" || current == ">>")
        {
            const unsigned closes = current == ">" ? 1 : 2;
            if (depth < closes)
            {
                return false;
            }
            depth -= closes;
            if (depth == 0)
            {
                return is_template_angle_after_close(ctx, j, type_evidence);
            }
        }
        else if (jump_matched_paren_or_bracket(ctx, j, current))
        {
            type_evidence |= current == "(";
        }
        else if (is_template_type_evidence(ctx, j, current))
        {
            type_evidence = true;
        }
        else if (is_template_body_breaker(ctx.parts[j], current))
        {
            return false;
        }
    }
    return false;
}

bool has_template_name_hint(const LayoutContext& ctx, std::size_t index, std::string_view name)
{
    return part_text(ctx.parts, index - 2) == "::" || (!name.empty() && name.front() >= 'A' && name.front() <= 'Z')
        || std::find(ctx.type_names.begin(), ctx.type_names.end(), name) != ctx.type_names.end();
}

bool template_candidate(const LayoutContext& ctx, std::size_t index)
{
    if (index == 0 || part_text(ctx.parts, index) != "<")
    {
        return false;
    }
    const auto name = part_text(ctx.parts, index - 1);
    if (one_of(name, {"template", "static_cast", "dynamic_cast", "reinterpret_cast", "const_cast"}))
    {
        return true;
    }
    if (ctx.parts[index - 1].token.kind != Kind::identifier
        || one_of(name, {"operator", "return", "co_return", "throw", "case"}))
    {
        return false;
    }
    return has_template_name_hint(ctx, index, name) || scan_template_candidate_body(ctx, index);
}

void commit_template_angle_span(
    LayoutContext& ctx,
    std::size_t& start,
    const std::vector<std::size_t>& angles,
    const std::vector<std::pair<std::size_t,
    std::size_t>>& matches,
    std::size_t close_idx,
    bool jumped_group
)
{
    const auto prior = part_text(ctx.parts, previous_code(ctx.parts, start - 1));
    if (one_of(prior, {"return", "co_return", "throw", "="}) && close_idx + 1 < ctx.parts.size()
        && (ctx.parts[close_idx + 1].token.kind == Kind::identifier || ctx.parts[close_idx + 1].token.kind
        == Kind::number))
    {
        return;
    }
    for (const auto angle : angles)
    {
        ctx.parts[angle].angle = true;
    }
    for (const auto& [open, close] : matches)
    {
        ctx.parts[open].angle_close = close;
    }
    ctx.parts[close_idx].template_head = part_text(ctx.parts, start - 1) == "template";
    if (!jumped_group)
    {
        start = close_idx;
    }
}

bool close_template_angle_tokens(
    std::size_t j,
    std::string_view current,
    std::vector<std::size_t>& angles,
    std::vector<std::size_t>& openings,
    std::vector<std::pair<std::size_t,
    std::size_t>>& matches,
    unsigned& depth
)
{
    const unsigned closes = current == ">" ? 1 : 2;
    if (depth < closes)
    {
        return false;
    }
    angles.push_back(j);
    for (unsigned count = 0; count < closes; ++count)
    {
        matches.emplace_back(openings.back(), j);
        openings.pop_back();
    }
    depth -= closes;
    return true;
}

bool is_template_span_terminator(const Part& part, std::string_view current)
{
    return part.token.kind != Kind::directive && !comment(part) && one_of(current, {";", "{", "}", ")", "]"});
}

void scan_template_angle_span(LayoutContext& ctx, std::size_t& start)
{
    std::vector<std::size_t> angles{start};
    std::vector<std::size_t> openings{start};
    std::vector<std::pair<std::size_t, std::size_t>> matches;
    unsigned depth = 1;
    bool jumped_group = false;
    for (auto j = start + 1; j < ctx.parts.size(); ++j)
    {
        const auto current = part_text(ctx.parts, j);
        if (is_nested_template_open(ctx, j, current))
        {
            angles.push_back(j);
            openings.push_back(j);
            ++depth;
        }
        else if (current == ">" || current == ">>")
        {
            if (!close_template_angle_tokens(j, current, angles, openings, matches, depth))
            {
                break;
            }
            if (depth == 0)
            {
                commit_template_angle_span(ctx, start, angles, matches, j, jumped_group);
                break;
            }
        }
        else if (jump_matched_paren_or_bracket(ctx, j, current))
        {
            jumped_group = true;
        }
        else if (is_template_span_terminator(ctx.parts[j], current))
        {
            break;
        }
    }
}
}
void mark_angles(LayoutContext& ctx)
{
    if (ctx.language != Language::cpp)
    {
        return;
    }
    for (std::size_t start = 0; start < ctx.parts.size(); ++start)
    {
        if (!ctx.parts[start].angle && template_candidate(ctx, start))
        {
            scan_template_angle_span(ctx, start);
        }
    }
}
namespace
{
void scan_template_header_type_names(LayoutContext& ctx, std::size_t open, std::size_t close)
{
    for (auto j = open + 1; j < close; ++j)
    {
        if (ctx.parts[j].angle_close != missing)
        {
            j = ctx.parts[j].angle_close;
        }
        else if (one_of(part_text(ctx.parts, j), {"(", "[", "{"}) && ctx.parts[j].match != missing)
        {
            j = ctx.parts[j].match;
        }
        else if (ctx.parts[j].token.kind == Kind::identifier && ctx.parts[j - 1].token.kind == Kind::identifier
            && one_of(part_text(ctx.parts, j + 1), {",", ">", ">>", "="}))
        {
            ctx.type_names.push_back(part_text(ctx.parts, j));
        }
    }
}
}
void collect_template_type_names(LayoutContext& ctx)
{
    for (std::size_t i = 1; i < ctx.parts.size(); ++i)
    {
        if (part_text(ctx.parts, i - 1) == "template" && ctx.parts[i].angle && ctx.parts[i].angle_close != missing)
        {
            scan_template_header_type_names(ctx, i, ctx.parts[i].angle_close);
        }
    }
}
}
