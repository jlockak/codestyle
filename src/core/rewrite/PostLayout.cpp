#include "core/rewrite/PostLayout.h"

#include "core/rewrite/CommentReflow.h"
#include "core/lex/Text.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
enum class Alignment
{
    declaration, assignment, trailing_comment
};

struct PhysicalLine
{
    std::size_t first = missing;
    std::size_t last = missing;
    bool opaque = false;
};

struct AlignCandidate
{
    std::size_t offset;
    std::size_t column;
    std::size_t width;
    std::size_t part_index;
};
std::vector<PhysicalLine> build_physical_lines(
    const LayoutContext& ctx,
    const std::vector<Token>& tokens,
    const std::vector<std::size_t>& starts
)
{
    std::vector<PhysicalLine> lines(starts.size());
    for (std::size_t i = 0; i < tokens.size(); ++i)
    {
        const auto first = line_at(starts, tokens[i].begin);
        const auto last = line_at(starts, tokens[i].end - 1);
        const auto& part = ctx.parts[i];
        const bool opaque = first != last || part.frozen || !part.in_range || part.token.kind == Kind::directive
            || part.token.kind == Kind::bom;
        for (auto row = first; row <= last; ++row)
        {
            if (lines[row].first == missing)
            {
                lines[row].first = i;
            }
            lines[row].last = i;
            lines[row].opaque |= opaque;
        }
    }
    return lines;
}

std::size_t trailing_comment_align_token(const std::vector<Part>& parts, const PhysicalLine& line)
{
    if (parts[line.last].token.kind != Kind::line_comment)
    {
        return missing;
    }
    for (auto i = line.first; i < line.last; ++i)
    {
        if (one_of(part_text(parts, i), {"{", "}"}) && block(parts[i].scope))
        {
            return missing;
        }
    }
    return line.last;
}

std::size_t find_statement_equals(
    const std::vector<Part>& parts,
    std::size_t first,
    std::size_t end,
    std::size_t parent
)
{
    auto equals = missing;
    for (auto i = first; i < end; ++i)
    {
        if (parts[i].parent != parent)
        {
            continue;
        }
        if (part_text(parts, i) == "=")
        {
            if (equals != missing)
            {
                return missing;
            }
            equals = i;
        }
        if (one_of(part_text(parts, i), {",", "{", "}", ";"}) || comment(parts[i]))
        {
            return missing;
        }
    }
    return equals;
}

bool is_declaration_type_lead(const LayoutContext& ctx, std::string_view first)
{
    return type_word(first) || std::find(ctx.type_names.begin(), ctx.type_names.end(), first) != ctx.type_names.end();
}

bool is_decl_qualifier_or_template(const Part& part)
{
    return part.token.kind == Kind::identifier || part.angle || part.text == "::";
}

std::size_t declaration_align_token(
    const LayoutContext& ctx,
    const PhysicalLine& line,
    std::size_t end,
    std::size_t equals
)
{
    const auto first = part_text(ctx.parts, line.first);
    const auto name = (equals == missing ? end : equals) - 1;
    if (!is_declaration_type_lead(ctx, first) || name <= line.first || ctx.parts[name].token.kind != Kind::identifier)
    {
        return missing;
    }
    auto target = name;
    for (auto i = line.first; i < name; ++i)
    {
        if (is_decl_qualifier_or_template(ctx.parts[i]))
        {
            continue;
        }
        if (ctx.parts[i].role != Role::declarator)
        {
            return missing;
        }
        const auto align_mode = part_text(ctx.parts, i)
            == "*" ? ctx.settings.pointer_alignment : ctx.settings.reference_alignment;
        if (align_mode != PointerAlign::type)
        {
            target = std::min(target, i);
        }
    }
    return target;
}

std::size_t alignment_token(const LayoutContext& ctx, const PhysicalLine& line, Alignment alignment)
{
    if (line.opaque || line.first == missing || line.first == line.last)
    {
        return missing;
    }
    if (alignment == Alignment::trailing_comment)
    {
        return trailing_comment_align_token(ctx.parts, line);
    }
    auto end = line.last;
    if (ctx.parts[end].token.kind == Kind::line_comment)
    {
        --end;
    }
    const auto parent = ctx.parts[line.first].parent;
    if (part_text(ctx.parts, end) != ";" || (parent != missing && part_text(ctx.parts, parent) != "{"))
    {
        return missing;
    }
    const auto equals = find_statement_equals(ctx.parts, line.first, end, parent);
    if (alignment == Alignment::assignment)
    {
        return equals;
    }
    return declaration_align_token(ctx, line, end, equals);
}

void flush_alignment_group(
    const LayoutContext& ctx,
    std::vector<AlignCandidate>& group,
    std::vector<std::pair<std::size_t,
    std::size_t>>& edits,
    std::string_view align_setting
)
{
    std::size_t target = 0;
    for (const auto& candidate : group)
    {
        target = std::max(target, candidate.column);
    }
    const bool fits = std::ranges::all_of(group, [&](const AlignCandidate& candidate)
    {
        return candidate.width + target - candidate.column <= ctx.settings.max_line_length;
    });
    if (fits)
    {
        for (const auto& candidate : group)
        {
            if (target > candidate.column)
            {
                edits.emplace_back(candidate.offset, target - candidate.column);
                explain_at(ctx, ctx.parts[candidate.part_index].token.begin, "alignment", align_setting);
            }
        }
    }
    group.clear();
}

std::string_view alignment_setting_name(Alignment alignment)
{
    if (alignment == Alignment::assignment)
    {
        return "alignment.assignments"sv;
    }
    return alignment == Alignment::declaration ? "alignment.declarations"sv : "alignment.trailing_comments"sv;
}

void align(const LayoutContext& ctx, std::string& output, Alignment alignment)
{
    const auto tokens = lex_non_whitespace(output, ctx.language);
    if (tokens.size() != ctx.parts.size())
    {
        return;
    }
    const auto starts = line_starts(output);
    const auto lines = build_physical_lines(ctx, tokens, starts);
    std::vector<AlignCandidate> group;
    std::vector<std::pair<std::size_t, std::size_t>> edits;
    std::size_t previous_parent = missing;
    std::size_t previous_indent = 0;
    const auto align_setting = alignment_setting_name(alignment);
    for (std::size_t row = 0; row < lines.size(); ++row)
    {
        const auto& line = lines[row];
        const auto candidate = alignment_token(ctx, line, alignment);
        if (candidate == missing || candidate == 0 || preserve_part_gap(ctx.source, ctx.parts, ctx.settings, candidate))
        {
            flush_alignment_group(ctx, group, edits, align_setting);
            continue;
        }
        const auto parent = ctx.parts[line.first].parent;
        const auto bytes = std::string_view(output).substr(starts[row]);
        const auto indent = columns(bytes.substr(0, tokens[line.first].begin - starts[row]), ctx.settings.indent_size);
        if (parent != previous_parent || indent != previous_indent)
        {
            flush_alignment_group(ctx, group, edits, align_setting);
        }
        const auto offset = tokens[candidate].begin;
        const auto column = columns(bytes.substr(0, offset - starts[row]), ctx.settings.indent_size);
        const auto width = columns(bytes.substr(0, tokens[line.last].end - starts[row]), ctx.settings.indent_size);
        group.push_back({offset, column, width, candidate});
        previous_parent = parent;
        previous_indent = indent;
    }
    flush_alignment_group(ctx, group, edits, align_setting);
    for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit)
    {
        output.insert(edit->first, edit->second, ' ');
    }
}
struct IncludeItem
{
    std::size_t group;
    std::string lower;
    std::string raw_header;
    std::string_view line_slice;
    std::string_view sep;
};

struct IncludeEdit
{
    std::size_t begin;
    std::size_t end;
    std::string replacement;
};
IncludeItem make_include_item(
    const LayoutContext& ctx,
    const std::vector<Token>& tokens,
    const std::vector<std::size_t>& starts,
    std::string_view bytes,
    std::size_t idx,
    std::string hdr,
    bool ang
)
{
    const auto row = line_at(starts, tokens[idx].begin);
    const auto line_end = tokens[idx].end;
    std::string_view sep;
    if (row + 1 < starts.size())
    {
        sep = bytes.substr(line_end, starts[row + 1] - line_end);
    }
    return {
        ctx.settings.group_includes_angled ? (ang ? 1u : 0u) : 0u,
        ascii_lower(hdr),
        std::move(hdr),
        bytes.substr(starts[row], line_end - starts[row]),
        sep
    };
}

bool is_modifiable_directive_token(
    const LayoutContext& ctx,
    const std::vector<Token>& tokens,
    bool indexed,
    std::size_t idx
)
{
    if (tokens[idx].kind != Kind::directive)
    {
        return false;
    }
    return !indexed || (!ctx.parts[idx].frozen && ctx.parts[idx].in_range);
}

std::size_t collect_include_run(
    const LayoutContext& ctx,
    const std::vector<Token>& tokens,
    const std::vector<std::size_t>& starts,
    std::string_view bytes,
    bool indexed,
    std::size_t start_idx,
    std::vector<IncludeItem>& items
)
{
    std::string header;
    bool angled = false;
    if (!is_modifiable_directive_token(ctx, tokens, indexed, start_idx)
        || !parse_include_directive(tokens[start_idx].spelling(bytes), ctx.language, header, angled))
    {
        return start_idx;
    }
    items.push_back(make_include_item(ctx, tokens, starts, bytes, start_idx, std::move(header), angled));
    auto j = start_idx + 1;
    auto prev_row = line_at(starts, tokens[start_idx].begin);
    while (j < tokens.size() && is_modifiable_directive_token(ctx, tokens, indexed, j))
    {
        const auto next_row = line_at(starts, tokens[j].begin);
        std::string next_hdr;
        bool next_ang = false;
        if (next_row != prev_row + 1
            || !parse_include_directive(tokens[j].spelling(bytes), ctx.language, next_hdr, next_ang))
        {
            break;
        }
        items.push_back(make_include_item(ctx, tokens, starts, bytes, j, std::move(next_hdr), next_ang));
        prev_row = next_row;
        ++j;
    }
    return j;
}

std::optional<std::string> sort_include_block(const std::vector<IncludeItem>& items, std::string_view original_span)
{
    if (items.size() <= 1)
    {
        return std::nullopt;
    }
    std::vector<std::size_t> order(items.size());
    for (std::size_t k = 0; k < items.size(); ++k)
    {
        order[k] = k;
    }
    std::stable_sort(order.begin(), order.end(), [&](std::size_t a, std::size_t b)
    {
        if (items[a].group != items[b].group)
        {
            return items[a].group < items[b].group;
        }
        if (items[a].lower != items[b].lower)
        {
            return items[a].lower < items[b].lower;
        }
        return items[a].raw_header < items[b].raw_header;
    });
    bool changed = false;
    for (std::size_t k = 0; k < order.size(); ++k)
    {
        changed |= order[k] != k;
    }
    if (!changed)
    {
        return std::nullopt;
    }
    std::string rebuilt;
    for (std::size_t k = 0; k < order.size(); ++k)
    {
        rebuilt.append(items[order[k]].line_slice);
        if (k + 1 < order.size())
        {
            rebuilt.append(items[k].sep);
        }
    }
    return rebuilt != original_span ? std::optional<std::string>(std::move(rebuilt)) : std::nullopt;
}
}
void align_output(const LayoutContext& ctx, std::string& output)
{
    if (ctx.settings.align_declarations)
    {
        align(ctx, output, Alignment::declaration);
    }
    if (ctx.settings.align_assignments)
    {
        align(ctx, output, Alignment::assignment);
    }
    if (ctx.settings.align_trailing_comments)
    {
        align(ctx, output, Alignment::trailing_comment);
    }
}

void sort_includes_output(const LayoutContext& ctx, std::string& output)
{
    if (ctx.settings.sort_includes == IncludeSort::preserve)
    {
        return;
    }
    const auto tokens = lex_non_whitespace(output, ctx.language);
    const auto starts = line_starts(output);
    const std::string_view bytes(output);
    const bool indexed = tokens.size() == ctx.parts.size();
    std::vector<IncludeEdit> edits;
    for (std::size_t i = 0; i < tokens.size();)
    {
        std::vector<IncludeItem> items;
        const auto j = collect_include_run(ctx, tokens, starts, bytes, indexed, i, items);
        if (j == i)
        {
            ++i;
            continue;
        }
        const auto span_begin = starts[line_at(starts, tokens[i].begin)];
        const auto span_end = tokens[j - 1].end;
        if (auto rebuilt = sort_include_block(items, bytes.substr(span_begin, span_end - span_begin)))
        {
            if (indexed)
            {
                explain_at(ctx, ctx.parts[i].token.begin, "include_sorting", "includes.sort");
            }
            edits.push_back({span_begin, span_end, std::move(*rebuilt)});
        }
        i = j;
    }
    for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit)
    {
        output.replace(edit->begin, edit->end - edit->begin, edit->replacement);
    }
}

void reflow_comment_output(const LayoutContext& ctx, std::string& output)
{
    if (!ctx.settings.reflow_comments)
    {
        return;
    }
    std::vector<std::optional<std::size_t>> source_offsets(ctx.parts.size());
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (ctx.parts[i].in_range)
        {
            source_offsets[i] = ctx.parts[i].token.begin;
        }
    }
    const auto edits = comment_reflow_edits(output, ctx.language, ctx.settings, source_offsets);
    const auto setting = ctx.settings.join_comment_paragraphs ? "comments.join_paragraphs" : "comments.reflow";
    for (const auto& edit : edits)
    {
        if (edit.source_offset)
        {
            explain_at(ctx, *edit.source_offset, "comment_reflow", setting);
        }
    }
    for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit)
    {
        output.replace(edit->begin, edit->end - edit->begin, edit->replacement);
    }
}
}
