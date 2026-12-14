#include "core/rewrite/OutputValidation.h"

#include "core/rewrite/CommentReflow.h"
#include "core/lex/Text.h"

#include <algorithm>
#include <string>
#include <vector>

namespace cstyle::detail
{
namespace
{
bool directive_matches(const LayoutContext& ctx, std::size_t part_idx, std::string_view out_text)
{
    if (ctx.parts[part_idx].token.kind != Kind::directive || ctx.parts[part_idx].frozen
        || !ctx.parts[part_idx].in_range || ctx.settings.preprocessor_indent != PreprocessorIndent::after_hash)
    {
        return out_text == part_text(ctx.parts, part_idx);
    }
    return normalize_directive(out_text, ctx.settings.preprocessor_indent)
        == normalize_directive(part_text(ctx.parts, part_idx), ctx.settings.preprocessor_indent);
}

bool cross_boundary_gap_matches(
    const LayoutContext& ctx,
    std::size_t part_idx,
    std::string_view new_gap,
    std::string_view orig
)
{
    if (!has_line(orig))
    {
        return ctx.parts[part_idx - 1].token.kind == Kind::bom || new_gap == orig;
    }
    if (!ctx.parts[part_idx].in_range)
    {
        return new_gap == range_exit_suffix(orig);
    }
    const auto prefix = range_enter_prefix(orig);
    if (!new_gap.starts_with(prefix))
    {
        return false;
    }
    return std::ranges::all_of(new_gap.substr(prefix.size()), is_horiz);
}

bool directive_gap_matches(const LayoutContext& ctx, std::size_t part_idx, std::string_view new_gap)
{
    if (!std::ranges::all_of(new_gap, is_space_or_eol))
    {
        return false;
    }
    const auto old_lines = line_breaks(part_gap(ctx.source, ctx.parts, part_idx));
    const auto new_lines = line_breaks(new_gap);
    return old_lines == 0 || (new_lines > 0 && new_lines <= old_lines);
}

bool gap_matches(const LayoutContext& ctx, std::size_t part_idx, std::string_view new_gap)
{
    if (preserve_part_gap(ctx.source, ctx.parts, ctx.settings, part_idx))
    {
        return new_gap == part_gap(ctx.source, ctx.parts, part_idx);
    }
    const auto& left = ctx.parts[part_idx - 1];
    const auto& right = ctx.parts[part_idx];
    if (left.in_range != right.in_range)
    {
        return cross_boundary_gap_matches(ctx, part_idx, new_gap, part_gap(ctx.source, ctx.parts, part_idx));
    }
    if (left.token.kind == Kind::line_comment && comment_ending(new_gap)
        != comment_ending(part_gap(ctx.source, ctx.parts, part_idx)))
    {
        return false;
    }
    if (ctx.settings.preprocessor_indent != PreprocessorIndent::preserve && (right.token.kind == Kind::directive
        || left.token.kind == Kind::directive))
    {
        return directive_gap_matches(ctx, part_idx, new_gap);
    }
    return true;
}

bool is_orig_include(const LayoutContext& ctx, std::size_t idx)
{
    std::string hdr;
    bool ang = false;
    return idx < ctx.parts.size() && ctx.parts[idx].token.kind == Kind::directive && !ctx.parts[idx].frozen
        && ctx.parts[idx].in_range && parse_include_directive(part_text(ctx.parts, idx), ctx.language, hdr, ang);
}

bool is_out_include(const std::vector<Token>& updated, std::string_view output, Language language, std::size_t idx)
{
    std::string hdr;
    bool ang = false;
    return idx < updated.size() && updated[idx].kind == Kind::directive
        && parse_include_directive(updated[idx].spelling(output), language, hdr, ang);
}

bool collect_normalized_out_includes(
    const LayoutContext& ctx,
    const std::vector<Token>& updated,
    std::string_view output,
    std::size_t j,
    std::size_t j_end,
    std::vector<std::string>& out_norm
)
{
    for (auto k = j; k < j_end; ++k)
    {
        if (k > j && !std::ranges::all_of(
            output.substr(updated[k - 1].end, updated[k].begin - updated[k - 1].end),
            is_space_or_eol
        ))
        {
            return false;
        }
        out_norm.push_back(normalize_directive(updated[k].spelling(output), ctx.settings.preprocessor_indent));
    }
    return true;
}

std::pair<std::size_t, std::size_t> measure_include_runs(
    const LayoutContext& ctx,
    const std::vector<Token>& updated,
    std::string_view output,
    std::size_t i,
    std::size_t j
)
{
    auto i_end = i + 1;
    while (is_orig_include(ctx, i_end) && line_breaks(part_gap(ctx.source, ctx.parts, i_end)) == 1)
    {
        ++i_end;
    }
    auto j_end = j + 1;
    while (is_out_include(updated, output, ctx.language, j_end)
        && line_breaks(output.substr(updated[j_end - 1].end, updated[j_end].begin - updated[j_end - 1].end)) == 1)
    {
        ++j_end;
    }
    return {i_end, j_end};
}

bool match_include_run(
    const LayoutContext& ctx,
    const std::vector<Token>& updated,
    std::string_view output,
    std::size_t& i,
    std::size_t& j
)
{
    if (ctx.settings.sort_includes == IncludeSort::preserve || !is_orig_include(ctx, i)
        || !is_out_include(updated, output, ctx.language, j))
    {
        return false;
    }
    const auto [i_end, j_end] = measure_include_runs(ctx, updated, output, i, j);
    if (i_end - i != j_end - j)
    {
        return false;
    }
    std::vector<std::string> orig_norm;
    std::vector<std::string> out_norm;
    for (auto k = i; k < i_end; ++k)
    {
        orig_norm.push_back(normalize_directive(part_text(ctx.parts, k), ctx.settings.preprocessor_indent));
    }
    if (!collect_normalized_out_includes(ctx, updated, output, j, j_end, out_norm))
    {
        return false;
    }
    std::sort(orig_norm.begin(), orig_norm.end());
    std::sort(out_norm.begin(), out_norm.end());
    if (orig_norm != out_norm)
    {
        return false;
    }
    i = i_end;
    j = j_end;
    return true;
}

bool validates_without_reflow(const LayoutContext& ctx, const std::vector<Token>& updated, std::string_view output)
{
    std::size_t i = 0;
    std::size_t j = 0;
    while (i < ctx.parts.size() && j < updated.size())
    {
        if (i > 0 && j > 0)
        {
            const auto new_gap = output.substr(updated[j - 1].end, updated[j].begin - updated[j - 1].end);
            if (!gap_matches(ctx, i, new_gap))
            {
                return false;
            }
        }
        if (match_include_run(ctx, updated, output, i, j))
        {
            continue;
        }
        if (updated[j].kind != ctx.parts[i].token.kind || !directive_matches(ctx, i, updated[j].spelling(output)))
        {
            return false;
        }
        ++i;
        ++j;
    }
    return i == ctx.parts.size() && j == updated.size();
}

bool is_out_cstyle_marker(const std::vector<Token>& updated, std::string_view output, std::size_t idx)
{
    if (!is_cstyle_marker(updated[idx], output))
    {
        return false;
    }
    auto pos = updated[idx].begin;
    while (pos > 0 && is_horiz(output[pos - 1]))
    {
        --pos;
    }
    return pos == 0 || has_line(output.substr(pos - 1, 1));
}

bool anchor_gap_matches(
    const LayoutContext& ctx,
    const std::vector<Token>& updated,
    std::string_view output,
    std::size_t i,
    std::size_t j,
    std::size_t prev_anchor_i,
    std::size_t prev_anchor_j
)
{
    if (i == 0 || j == 0)
    {
        return true;
    }
    const auto new_gap = output.substr(updated[j - 1].end, updated[j].begin - updated[j - 1].end);
    if (prev_anchor_i == i - 1 && prev_anchor_j == j - 1)
    {
        return gap_matches(ctx, i, new_gap);
    }
    if (ctx.parts[i - 1].token.kind == Kind::line_comment && updated[j - 1].kind == Kind::line_comment)
    {
        return comment_ending(new_gap) == comment_ending(part_gap(ctx.source, ctx.parts, i));
    }
    return true;
}

bool consume_unanchored_comments(
    const LayoutContext& ctx,
    const std::vector<Token>& updated,
    std::string_view output,
    bool in_frozen_out,
    std::size_t& i,
    std::size_t& j
)
{
    std::vector<std::string_view> orig_words;
    std::vector<std::string_view> new_words;
    while (i < ctx.parts.size() && comment(ctx.parts[i]) && !ctx.parts[i].frozen)
    {
        append_comment_words(part_text(ctx.parts, i), ctx.parts[i].token.kind, orig_words);
        ++i;
    }
    while (j < updated.size() && (updated[j].kind == Kind::line_comment || updated[j].kind == Kind::block_comment)
        && !is_out_cstyle_marker(updated, output, j) && !in_frozen_out)
    {
        append_comment_words(updated[j].spelling(output), updated[j].kind, new_words);
        ++j;
    }
    return orig_words == new_words;
}

bool match_single_anchor_token(
    const LayoutContext& ctx,
    const std::vector<Token>& updated,
    std::string_view output,
    bool& in_frozen_out,
    std::size_t i,
    std::size_t j
)
{
    const auto out_text = updated[j].spelling(output);
    if (updated[j].kind != ctx.parts[i].token.kind || !directive_matches(ctx, i, out_text))
    {
        return false;
    }
    if (is_out_cstyle_marker(updated, output, j))
    {
        in_frozen_out = out_text.find("off") != out_text.npos;
    }
    return true;
}

bool validates_with_reflow(const LayoutContext& ctx, const std::vector<Token>& updated, std::string_view output)
{
    std::size_t i = 0;
    std::size_t j = 0;
    std::size_t prev_anchor_i = missing;
    std::size_t prev_anchor_j = missing;
    bool in_frozen_out = false;
    while (true)
    {
        if (!consume_unanchored_comments(ctx, updated, output, in_frozen_out, i, j))
        {
            return false;
        }
        if (i == ctx.parts.size() || j == updated.size())
        {
            return i == ctx.parts.size() && j == updated.size();
        }
        if (!anchor_gap_matches(ctx, updated, output, i, j, prev_anchor_i, prev_anchor_j))
        {
            return false;
        }
        if (match_include_run(ctx, updated, output, i, j))
        {
            prev_anchor_i = i - 1;
            prev_anchor_j = j - 1;
            continue;
        }
        if (!match_single_anchor_token(ctx, updated, output, in_frozen_out, i, j))
        {
            return false;
        }
        prev_anchor_i = i++;
        prev_anchor_j = j++;
    }
}
}
bool validates_output(const LayoutContext& ctx, std::string_view output)
{
    const auto updated = lex_non_whitespace(output, ctx.language);
    return ctx.settings.reflow_comments ? validates_with_reflow(ctx, updated, output) : validates_without_reflow(
        ctx,
        updated,
        output
    );
}
}
