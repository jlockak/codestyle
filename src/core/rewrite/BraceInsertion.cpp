#include "core/rewrite/BraceInsertion.h"

#include "core/rewrite/StatementEnd.h"

#include "core/lex/Text.h"

#include <algorithm>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
std::vector<bool> collect_do_while_tails(const std::vector<Part>& parts, Language language)
{
    std::vector<bool> do_while_tail(parts.size(), false);
    for (std::size_t i = 0; i < parts.size(); ++i)
    {
        if (part_text(parts, i) != "do" || !span_safe(parts, i, i))
        {
            continue;
        }
        const auto first_body = next_code(parts, i);
        if (first_body == missing || !span_safe(parts, i, first_body))
        {
            continue;
        }
        const auto body_end = find_statement_end(parts, language, first_body, parts[i].parent);
        const auto kw = body_end != missing ? next_code(parts, body_end) : missing;
        if (kw != missing && part_text(parts, kw) == "while")
        {
            do_while_tail[kw] = true;
        }
    }
    return do_while_tail;
}

std::size_t control_statement_keyword(
    const std::vector<Part>& parts,
    Language language,
    const std::vector<bool>& do_while_tail,
    std::size_t i
)
{
    const auto tok = part_text(parts, i);
    if (tok == ")")
    {
        const auto kw = control_head(parts, language, i);
        if (kw == missing || !one_of(part_text(parts, kw), {"if", "for", "while", "switch"}) || do_while_tail[kw])
        {
            return missing;
        }
        return kw;
    }
    return one_of(tok, {"else", "do"}) ? i : missing;
}

bool range_and_tokens_eligible(
    const std::vector<Part>& parts,
    std::size_t stmt_kw,
    std::size_t header_end,
    std::size_t body_end
)
{
    if (parts[stmt_kw].frozen || parts[header_end].frozen || parts[body_end].frozen)
    {
        return false;
    }
    for (auto k = stmt_kw; k <= body_end; ++k)
    {
        if (parts[k].excluded || !parts[k].in_range || parts[k].linkage_token || parts[k].macro_wrapper)
        {
            return false;
        }
    }
    return true;
}
struct BraceEdit
{
    std::size_t after_part;
    std::size_t offset;
    std::string bytes;
};
BraceEdit build_open_insertion(
    const LayoutContext& ctx,
    const std::vector<std::size_t>& starts,
    std::size_t header_end,
    std::size_t first_body,
    std::string_view eol
)
{
    auto open_anchor = header_end;
    const auto h_line = line_at(starts, ctx.parts[header_end].token.end - 1);
    while (open_anchor + 1 < first_body && comment(ctx.parts[open_anchor + 1])
           && line_at(starts, ctx.parts[open_anchor + 1].token.begin) == h_line)
    {
        ++open_anchor;
    }
    std::string open_bytes;
    if (ctx.parts[open_anchor].token.kind == Kind::line_comment)
    {
        const auto ending = comment_ending(part_gap(ctx.source, ctx.parts, open_anchor + 1));
        open_bytes = std::string(ending.empty() ? eol : ending) + "{ ";
    }
    else if (ctx.settings.break_controls && !has_line(part_gap(ctx.source, ctx.parts, open_anchor + 1)))
    {
        open_bytes = std::string(eol) + "{ ";
    }
    else
    {
        open_bytes = " { ";
    }
    return {open_anchor, ctx.parts[open_anchor].token.end, std::move(open_bytes)};
}

std::size_t advance_close_anchor(const LayoutContext& ctx, const std::vector<std::size_t>& starts, std::size_t body_end)
{
    const auto b_line = line_at(starts, ctx.parts[body_end].token.end - 1);
    for (auto scan = body_end + 1; scan < ctx.parts.size() && line_at(starts, ctx.parts[scan].token.begin)
        == b_line; ++scan)
    {
        if (!comment(ctx.parts[scan]))
        {
            return body_end;
        }
    }
    auto close_anchor = body_end;
    while (close_anchor + 1 < ctx.parts.size() && comment(ctx.parts[close_anchor + 1])
           && line_at(starts, ctx.parts[close_anchor + 1].token.begin) == b_line)
    {
        ++close_anchor;
    }
    return close_anchor;
}

BraceEdit build_close_insertion(
    const LayoutContext& ctx,
    const std::vector<std::size_t>& starts,
    std::size_t body_end,
    std::string_view eol
)
{
    const auto close_anchor = advance_close_anchor(ctx, starts, body_end);
    const bool has_following = close_anchor + 1 < ctx.parts.size();
    std::string close_bytes;
    if (ctx.parts[close_anchor].token.kind == Kind::line_comment)
    {
        const auto ending = has_following ? comment_ending(part_gap(ctx.source, ctx.parts, close_anchor + 1)) : ""sv;
        close_bytes = std::string(ending.empty() ? eol : ending) + (has_following ? "} " : "}");
    }
    else
    {
        close_bytes = has_following ? " } " : " }";
    }
    return {close_anchor, ctx.parts[close_anchor].token.end, std::move(close_bytes)};
}

void build_rewritten_plan(const LayoutContext& ctx, std::vector<BraceEdit>& edits, BraceInsertionPlan& plan)
{
    std::stable_sort(edits.begin(), edits.end(), [](const BraceEdit& a, const BraceEdit& b)
    {
        if (a.after_part != b.after_part)
        {
            return a.after_part < b.after_part;
        }
        return a.offset < b.offset;
    });
    plan.rewritten.reserve(ctx.source.size() + edits.size() * 4);
    std::size_t cursor = 0;
    std::size_t ins_idx = 0;
    for (std::size_t p = 0; p < ctx.parts.size(); ++p)
    {
        plan.in_range.push_back(ctx.parts[p].in_range);
        plan.inserted_is_open.push_back(false);
        while (ins_idx < edits.size() && edits[ins_idx].after_part == p)
        {
            const auto& ins = edits[ins_idx];
            plan.rewritten.append(ctx.source.substr(cursor, ins.offset - cursor));
            plan.rewritten.append(ins.bytes);
            cursor = ins.offset;
            plan.explain_insertions.push_back({ins.offset, ins.bytes.size()});
            plan.in_range.push_back(true);
            plan.inserted_is_open.push_back(true);
            explain_at(ctx, ins.offset, "brace_insertion", "braces.insert_control_braces");
            ++ins_idx;
        }
    }
    plan.rewritten.append(ctx.source.substr(cursor));
}

std::optional<std::pair<std::size_t, std::size_t>> eligible_unbraced_span(
    const LayoutContext& ctx,
    const std::vector<bool>& do_while_tail,
    std::size_t i
)
{
    const auto stmt_kw = control_statement_keyword(ctx.parts, ctx.language, do_while_tail, i);
    if (stmt_kw == missing)
    {
        return {};
    }
    const auto first_body = next_code(ctx.parts, i);
    if (first_body == missing || part_text(ctx.parts, first_body) == "{" || (part_text(ctx.parts, i) == "else"
        && part_text(ctx.parts, first_body) == "if") || !span_safe(ctx.parts, stmt_kw, first_body))
    {
        return {};
    }
    const auto body_end = find_statement_end(ctx.parts, ctx.language, first_body, ctx.parts[stmt_kw].parent);
    if (body_end == missing || !range_and_tokens_eligible(ctx.parts, stmt_kw, i, body_end))
    {
        return {};
    }
    return std::pair{first_body, body_end};
}
}
bool prepare_brace_insertions(const LayoutContext& ctx, BraceInsertionPlan& plan)
{
    const auto do_while_tail = collect_do_while_tails(ctx.parts, ctx.language);
    const auto starts = line_starts(ctx.source);
    const auto eol = ctx.settings.crlf ? "\r\n"sv : "\n"sv;
    std::vector<BraceEdit> edits;
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        const auto span = eligible_unbraced_span(ctx, do_while_tail, i);
        if (!span)
        {
            continue;
        }
        edits.push_back(build_open_insertion(ctx, starts, i, span->first, eol));
        edits.push_back(build_close_insertion(ctx, starts, span->second, eol));
    }
    if (edits.empty())
    {
        return false;
    }
    build_rewritten_plan(ctx, edits, plan);
    return true;
}
}
