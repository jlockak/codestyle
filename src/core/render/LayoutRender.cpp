#include "core/render/LayoutRender.h"

#include "core/render/BoundaryModel.h"
#include "core/syntax/LayoutClassify.h"
#include "core/model/LayoutExplain.h"
#include "core/model/LayoutPolicy.h"
#include "core/model/LayoutSpacing.h"

#include <algorithm>
#include <optional>
#include <string_view>
#include <vector>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
struct WrappedList
{
    std::size_t open;
    std::size_t close;
    std::size_t base;
    std::size_t next_item = 0;
};

struct RenderState
{
    const LayoutContext& ctx;
    const Flat& flat;
    std::string_view eol;
    std::vector<WrappedList> lists;
    std::string output;
    std::size_t column = 0;
    std::size_t line_indent = 0;
    void update_column(std::string_view bytes)
    {
        for (const char c : bytes)
        {
            if (c == '\n' || c == '\r')
            {
                column = 0;
            }
            else if (c == '\t')
            {
                column += ctx.settings.indent_size - column % ctx.settings.indent_size;
            }
            else
            {
                ++column;
            }
        }
    }
};
std::size_t extend_trailing_list_tokens(const LayoutContext& ctx, const List& group, std::size_t last, std::size_t end)
{
    while (last + 1 < end && one_of(part_text(ctx.parts, last + 1), {";", ",", ")", "}", "]", ">", ">>", "{"}))
    {
        ++last;
    }
    if (group.kind == ListKind::function_parameters)
    {
        while (last + 1 < end && one_of(
            part_text(ctx.parts, last
                + 1),
            {"const", "volatile", "noexcept", "override", "final", "&", "&&", ";", "{"}
        ))
        {
            ++last;
        }
    }
    return last;
}

bool should_wrap(const LayoutContext& ctx, const List& group, const Flat& flat, std::size_t open, std::size_t column)
{
    const auto limit = max_inline_items(ctx.settings, group.kind);
    if (list_policy(ctx.settings, group.kind) == Wrap::always || (limit != 0 && group.item_starts.size() > limit))
    {
        return true;
    }
    const bool header_group = group.kind == ListKind::constructor_initializers || group.kind == ListKind::base_classes;
    auto last = header_group ? group.close - 1 : group.close;
    const auto end = flat.hard_end[open];
    if (end <= last)
    {
        return true;
    }
    last = extend_trailing_list_tokens(ctx, group, last, end);
    return column + flat.after[last] - flat.before[open] > ctx.settings.max_line_length;
}

bool should_attach_closing_delim(
    const Settings& settings,
    const std::vector<Part>& parts,
    const std::optional<List>& group,
    std::size_t i
)
{
    return !settings.closing_delimiters_own_line && one_of(parts[i].text, {")", ">", "}"}) && (!group || group->kind
        != ListKind::enum_members) && !comment(parts[i - 1]);
}

bool is_wrapped_list_item(
    const std::vector<Part>& parts,
    const WrappedList& active,
    const std::optional<List>& group,
    std::size_t i
)
{
    if (group)
    {
        return active.next_item < group->item_starts.size() && i == group->item_starts[active.next_item];
    }
    return i == active.open + 1 || (part_text(parts, i - 1) == "," && parts[i - 1].parent == active.open);
}

void apply_wrapped_list_step(
    RenderState& state,
    std::size_t i,
    Boundary& target,
    std::size_t& width,
    ExplainGapContext& gap_ctx
)
{
    if (state.lists.empty())
    {
        return;
    }
    const auto& parts = state.ctx.parts;
    auto& active = state.lists.back();
    const auto& group = state.ctx.classified_lists[active.open];
    if (i == active.close)
    {
        if (!should_attach_closing_delim(state.ctx.settings, parts, group, i))
        {
            target.lines = 1;
        }
        width = active.base;
        gap_ctx.wrapped_boundary = true;
        gap_ctx.wrapped_group = group ? &*group : nullptr;
        gap_ctx.wrapped_close = true;
        state.lists.pop_back();
    }
    else if (is_wrapped_list_item(parts, active, group, i))
    {
        ++active.next_item;
        target.lines = 1;
        width = active.base + state.ctx.settings.continuation;
        gap_ctx.wrapped_boundary = true;
        gap_ctx.wrapped_group = group ? &*group : nullptr;
    }
}

bool should_break_expression_here(
    const RenderState& state,
    std::size_t i,
    const Boundary& target,
    const ExplainGapContext& gap_ctx
)
{
    const auto& ctx = state.ctx;
    return !target.lines && !gap_ctx.wrapped_boundary && expression_break(ctx, i) && i != 0 && state.flat.line_end[i]
        > i && !comment(ctx.parts[i - 1]);
}

void try_expression_break(
    const RenderState& state,
    std::size_t i,
    Boundary& target,
    std::size_t& width,
    ExplainGapContext& gap_ctx
)
{
    const auto& ctx = state.ctx;
    if (!should_break_expression_here(state, i, target, gap_ctx))
    {
        return;
    }
    const auto end = state.flat.line_end[i];
    const auto next = std::min(end, state.flat.next_operator[i]);
    const auto remaining = state.flat.after[end - 1] - state.flat.before[i];
    const auto chunk = state.flat.after[next - 1] - state.flat.before[i];
    const bool force = expression_policy(ctx, i) == Wrap::always;
    if (force || (state.column + target.space + remaining > ctx.settings.max_line_length && (state.column
        + target.space + chunk >= ctx.settings.max_line_length || next == end)))
    {
        target.lines = 1;
        gap_ctx.expr_break = true;
        const auto statement = indent_width(ctx.settings, ctx.parts[i]);
        width = std::max(
            statement,
            state.lists.empty() ? statement : state.lists.back().base + ctx.settings.continuation
        ) + ctx.settings.continuation;
    }
}

void emit_cross_range_gap(RenderState& state, std::size_t i, std::size_t width)
{
    const auto& ctx = state.ctx;
    const auto original = part_gap(ctx.source, ctx.parts, i);
    if (ctx.parts[i].in_range)
    {
        state.output += range_enter_prefix(original);
        append_indent(state.output, ctx.settings, width);
        state.column = state.line_indent = width;
        return;
    }
    const auto suffix = range_exit_suffix(original);
    state.output += suffix;
    state.update_column(suffix);
    state.line_indent = state.column;
}

void emit_preserved_gap(RenderState& state, std::size_t i)
{
    const auto& ctx = state.ctx;
    const auto original = part_gap(ctx.source, ctx.parts, i);
    state.output += original;
    state.update_column(original);
    if (has_line(original) || i == 0)
    {
        state.line_indent = state.column;
    }
}

bool is_initial_directive(const LayoutContext& ctx, std::size_t i, const Boundary& target)
{
    return !target.lines && ctx.parts[i].token.kind == Kind::directive && (i == 0 || (i == 1 && ctx.parts[0].token.kind
        == Kind::bom));
}

void emit_gap(RenderState& state, std::size_t i, Boundary& target, std::size_t& width, ExplainGapContext& gap_ctx)
{
    const auto& ctx = state.ctx;
    if (target.preserve)
    {
        emit_preserved_gap(state, i);
        return;
    }
    if (i > 0 && ctx.parts[i - 1].in_range != ctx.parts[i].in_range)
    {
        emit_cross_range_gap(state, i, width);
        return;
    }
    if (is_initial_directive(ctx, i, target))
    {
        append_indent(state.output, ctx.settings, width);
        state.column = state.line_indent = width;
        return;
    }
    try_expression_break(state, i, target, width, gap_ctx);
    if (target.lines)
    {
        if (target.comment_line)
        {
            state.output += comment_ending(part_gap(ctx.source, ctx.parts, i));
        }
        for (auto count = target.lines - target.comment_line; count > 0; --count)
        {
            state.output += state.eol;
        }
        append_indent(state.output, ctx.settings, width);
        state.column = state.line_indent = width;
    }
    else if (target.space)
    {
        state.output += ' ';
        ++state.column;
    }
}

void maybe_open_fallback_list(RenderState& state, std::size_t i)
{
    const auto& ctx = state.ctx;
    const auto close = ctx.parts[i].match;
    if (close == missing || !all_in_range(ctx.parts, i, close) || state.flat.line_end[i] <= close)
    {
        return;
    }
    auto last = close;
    if (state.flat.line_end[i] > close + 1 && one_of(part_text(ctx.parts, close + 1), {";", "{"}))
    {
        ++last;
    }
    if (state.column + state.flat.after[last] - state.flat.before[i] > ctx.settings.max_line_length)
    {
        state.lists.push_back({i, close, state.line_indent});
    }
}

void maybe_open_list(
    RenderState& state,
    std::size_t i,
    const Boundary& target,
    bool colon_before,
    std::size_t saved_line_indent
)
{
    const auto& ctx = state.ctx;
    if (target.preserve)
    {
        return;
    }
    const auto& group = ctx.classified_lists[i];
    if (group && all_in_range(ctx.parts, i, group->close))
    {
        if (colon_before)
        {
            state.lists.push_back({i, group->close, saved_line_indent, 1});
        }
        else if (should_wrap(ctx, *group, state.flat, i, state.column))
        {
            state.lists.push_back({i, group->close, state.line_indent});
        }
        return;
    }
    if (is_fallback_list(ctx, i))
    {
        maybe_open_fallback_list(state, i);
    }
}

void emit_formatted_token(RenderState& state, const Part& right)
{
    const auto& ctx = state.ctx;
    if (right.token.kind == Kind::directive)
    {
        const auto text_out = format_directive(ctx.settings, right);
        if (ctx.trace && text_out != right.text)
        {
            explain_at(ctx, right.token.begin, "preprocessor_indent", "preprocessor.indent");
        }
        state.output += text_out;
        state.update_column(text_out);
        return;
    }
    state.output += right.text;
    if (right.token.kind != Kind::bom)
    {
        state.update_column(right.text);
    }
}

void emit_final_gap(RenderState& state)
{
    const auto& ctx = state.ctx;
    const bool preserve_eof = !ctx.parts.empty() && (!ctx.parts.back().in_range || ctx.parts.back().frozen
        || ctx.parts.back().token.kind == Kind::directive || ctx.parts.back().token.kind == Kind::line_comment);
    if (preserve_eof)
    {
        state.output += part_gap(ctx.source, ctx.parts, ctx.parts.size());
        return;
    }
    if (ctx.settings.final_newline)
    {
        if (ctx.trace && part_gap(ctx.source, ctx.parts, ctx.parts.size()) != state.eol)
        {
            explain_at(
                ctx,
                ctx.parts.empty() ? 0 : ctx.parts.back().token.end,
                "final_newline",
                "general.final_newline"
            );
        }
        state.output += state.eol;
    }
}

bool should_wrap_colon_before(
    const LayoutContext& ctx,
    const Flat& flat,
    std::size_t i,
    std::size_t column,
    const Boundary& target
)
{
    const auto& group = ctx.classified_lists[i];
    const bool cross_boundary = i > 0 && ctx.parts[i - 1].in_range != ctx.parts[i].in_range;
    if (target.preserve || cross_boundary || !group || group->kind != ListKind::constructor_initializers
        || ctx.settings.constructor_initializer_colon != ColonPlacement::before)
    {
        return false;
    }
    return all_in_range(ctx.parts, i, group->close) && should_wrap(ctx, *group, flat, i, column);
}
}
std::string render_layout(const LayoutContext& ctx)
{
    const auto eol = ctx.settings.crlf ? "\r\n"sv : "\n"sv;
    const auto flat = flat_layout(ctx);
    RenderState state{ctx, flat, eol};
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        const auto& right = ctx.parts[i];
        auto target = flat.boundary[i];
        auto width = indent_width(ctx.settings, right);
        ExplainGapContext gap_ctx{i};
        apply_wrapped_list_step(state, i, target, width, gap_ctx);
        const auto saved_line_indent = state.line_indent;
        if (should_wrap_colon_before(ctx, flat, i, state.column, target))
        {
            target.lines = 1;
            target.space = false;
            width = state.line_indent + ctx.settings.continuation;
            gap_ctx.colon_before = true;
        }
        const auto gap_start = state.output.size();
        emit_gap(state, i, target, width, gap_ctx);
        if (ctx.trace && !target.preserve)
        {
            gap_ctx.lines = target.lines;
            gap_ctx.space = target.space;
            gap_ctx.emitted = std::string_view(state.output).substr(gap_start);
            explain_gap_edit(ctx, gap_ctx);
        }
        maybe_open_list(state, i, target, gap_ctx.colon_before, saved_line_indent);
        emit_formatted_token(state, right);
    }
    emit_final_gap(state);
    return state.output;
}
}
