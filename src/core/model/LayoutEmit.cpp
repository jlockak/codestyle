#include "core/model/LayoutModel.h"

#include "core/lex/Text.h"

#include <algorithm>

namespace cstyle::detail
{
std::size_t directive_content_start(std::string_view text)
{
    std::size_t pos = 1;
    while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t'))
    {
        ++pos;
    }
    return pos;
}

std::string format_directive(const Settings& settings, const Part& part)
{
    if (part.frozen || !part.in_range || settings.preprocessor_indent != PreprocessorIndent::after_hash
        || !part.text.starts_with('#'))
    {
        return std::string(part.text);
    }
    const auto pos = directive_content_start(part.text);
    if (pos == part.text.size() || part.text[pos] == '\\' || has_line(part.text.substr(pos, 1)))
    {
        return std::string(part.text);
    }
    std::string result = "#";
    result.append(static_cast<std::size_t>(part.pp_depth) * settings.preprocessor_indent_size, ' ');
    result.append(part.text.substr(pos));
    return result;
}

void append_indent(std::string& output, const Settings& settings, std::size_t columns)
{
    if (settings.use_tabs)
    {
        output.append(columns / settings.indent_size, '\t');
        columns %= settings.indent_size;
    }
    output.append(columns, ' ');
}

std::size_t remap_explain_offset(const LayoutContext& ctx, std::size_t offset)
{
    std::size_t cumulative = 0;
    for (const auto& [orig_off, len] : ctx.explain_insertions)
    {
        const auto new_start = orig_off + cumulative;
        if (offset < new_start)
        {
            return offset - cumulative;
        }
        if (offset < new_start + len)
        {
            return orig_off;
        }
        cumulative += len;
    }
    return offset >= cumulative ? offset - cumulative : 0;
}

bool has_explanation_at(
    const LayoutContext& ctx,
    const Diagnostic& pos,
    std::string_view rule,
    std::string_view setting
)
{
    return std::ranges::any_of(ctx.explanations, [&](const Explanation& existing)
    {
        return existing.line == pos.line && existing.column == pos.column && existing.rule == rule && existing.setting
            == setting;
    });
}

void explain_at(const LayoutContext& ctx, std::size_t offset, std::string_view rule, std::string_view setting)
{
    if (!ctx.trace)
    {
        return;
    }
    const auto mapped = ctx.explain_insertions.empty() ? offset : remap_explain_offset(ctx, offset);
    const auto target_source = ctx.explain_source.empty() ? ctx.source : ctx.explain_source;
    const auto pos = diagnostic(target_source, std::min(mapped, target_source.size()), "");
    if (!has_explanation_at(ctx, pos, rule, setting))
    {
        ctx.explanations.push_back({pos.line, pos.column, std::string(rule), std::string(setting)});
    }
}

std::vector<Token> lex_non_whitespace(std::string_view bytes, Language language)
{
    std::vector<Token> tokens;
    for (const auto& token : lex(bytes, language))
    {
        if (token.kind != Kind::whitespace)
        {
            tokens.push_back(token);
        }
    }
    return tokens;
}
}
