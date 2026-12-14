#include "core/rewrite/StatementEnd.h"

#include "core/lex/Text.h"

namespace cstyle::detail
{
namespace
{
std::size_t skip_attribute_prefixes(const std::vector<Part>& parts, std::size_t pos)
{
    while (pos < parts.size() && part_text(parts, pos) == "[" && pos + 1 < parts.size()
        && part_text(parts, pos + 1) == "[" && parts[pos].match != missing)
    {
        const auto close = parts[pos].match;
        const auto next = span_safe(parts, pos, close) ? next_code(parts, close) : missing;
        if (next == missing || !span_safe(parts, close, next))
        {
            return missing;
        }
        pos = next;
    }
    return pos;
}

std::size_t skip_label_prefixes(const std::vector<Part>& parts, std::size_t pos, std::size_t expected_parent)
{
    while (pos < parts.size() && parts[pos].token.kind == Kind::identifier
        && !one_of(part_text(parts, pos), {"case", "default"}))
    {
        const auto colon = next_code(parts, pos);
        if (colon == missing || part_text(parts, colon) != ":" || parts[colon].parent != expected_parent)
        {
            break;
        }
        const auto next = span_safe(parts, pos, colon) ? next_code(parts, colon) : missing;
        if (next == missing || !span_safe(parts, colon, next))
        {
            return missing;
        }
        pos = next;
    }
    return pos;
}

std::size_t skip_statement_prefixes(const std::vector<Part>& parts, std::size_t pos, std::size_t expected_parent)
{
    pos = skip_attribute_prefixes(parts, pos);
    return pos == missing ? missing : skip_label_prefixes(parts, pos, expected_parent);
}

std::size_t find_compound_end(const std::vector<Part>& parts, std::size_t pos, std::size_t expected_parent)
{
    const auto close = parts[pos].match;
    if (close == missing || parts[pos].parent != expected_parent || !block_unexcluded(parts, pos, close))
    {
        return missing;
    }
    return close;
}

std::size_t resolve_else_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t then_end,
    std::size_t expected_parent,
    unsigned depth
)
{
    const auto after_then = next_code(parts, then_end);
    if (after_then == missing || part_text(parts, after_then) != "else" || parts[after_then].parent != expected_parent)
    {
        return then_end;
    }
    const auto else_start = next_code(parts, after_then);
    if (else_start == missing || !span_safe(parts, then_end + 1, else_start))
    {
        return missing;
    }
    return find_statement_end(parts, language, else_start, expected_parent, depth + 1);
}

std::size_t find_if_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t pos,
    std::size_t expected_parent,
    unsigned depth
)
{
    auto next = next_code(parts, pos);
    if (next != missing && language == Language::cpp && part_text(parts, next) == "constexpr")
    {
        next = next_code(parts, next);
    }
    if (next == missing || part_text(parts, next) != "(" || parts[next].match == missing)
    {
        return missing;
    }
    const auto then_start = next_code(parts, parts[next].match);
    if (then_start == missing || !span_safe(parts, pos, then_start))
    {
        return missing;
    }
    const auto then_end = find_statement_end(parts, language, then_start, expected_parent, depth + 1);
    return then_end == missing ? missing : resolve_else_end(parts, language, then_end, expected_parent, depth);
}

std::size_t find_loop_or_switch_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t pos,
    std::size_t expected_parent,
    unsigned depth
)
{
    const auto open = next_code(parts, pos);
    if (open == missing || part_text(parts, open) != "(" || parts[open].match == missing)
    {
        return missing;
    }
    const auto body_start = next_code(parts, parts[open].match);
    if (body_start == missing || !span_safe(parts, pos, body_start))
    {
        return missing;
    }
    return find_statement_end(parts, language, body_start, expected_parent, depth + 1);
}

std::size_t matched_open_paren(const std::vector<Part>& parts, std::size_t kw)
{
    const auto open = kw == missing ? missing : next_code(parts, kw);
    return (open != missing && part_text(parts, open) == "(") ? parts[open].match : missing;
}

std::size_t find_do_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t pos,
    std::size_t expected_parent,
    unsigned depth
)
{
    const auto body_start = next_code(parts, pos);
    if (body_start == missing || !span_safe(parts, pos, body_start))
    {
        return missing;
    }
    const auto body_end = find_statement_end(parts, language, body_start, expected_parent, depth + 1);
    const auto kw = body_end == missing ? missing : next_code(parts, body_end);
    const auto close_paren = (kw != missing && part_text(parts, kw)
        == "while") ? matched_open_paren(parts, kw) : missing;
    const auto semi = close_paren == missing ? missing : next_code(parts, close_paren);
    if (semi == missing || part_text(parts, semi) != ";" || !span_safe(parts, body_end + 1, semi))
    {
        return missing;
    }
    return semi;
}

std::optional<std::size_t> next_catch_block_end(
    const std::vector<Part>& parts,
    std::size_t end,
    std::size_t expected_parent,
    bool& failed
)
{
    failed = false;
    const auto c_kw = next_code(parts, end);
    if (c_kw == missing || part_text(parts, c_kw) != "catch" || parts[c_kw].parent != expected_parent)
    {
        return std::nullopt;
    }
    const auto close_paren = matched_open_paren(parts, c_kw);
    const auto b_open = close_paren == missing ? missing : next_code(parts, close_paren);
    const auto next_end = (b_open != missing && part_text(parts, b_open) == "{" && span_safe(parts, end
        + 1, b_open)) ? parts[b_open].match : missing;
    if (next_end == missing || !block_unexcluded(parts, b_open, next_end))
    {
        failed = true;
        return std::nullopt;
    }
    return next_end;
}

std::size_t find_try_end(const std::vector<Part>& parts, std::size_t pos, std::size_t expected_parent)
{
    const auto open = next_code(parts, pos);
    const auto first_end = (open != missing && part_text(parts, open) == "{" && parts[open].match != missing
        && span_safe(parts, pos, open)) ? parts[open].match : missing;
    if (first_end == missing || !block_unexcluded(parts, open, first_end))
    {
        return missing;
    }
    auto end = first_end;
    for (;;)
    {
        bool failed = false;
        const auto next_end = next_catch_block_end(parts, end, expected_parent, failed);
        if (failed)
        {
            return missing;
        }
        if (!next_end)
        {
            return end;
        }
        end = *next_end;
    }
}

std::size_t find_simple_statement_end(const std::vector<Part>& parts, std::size_t pos, std::size_t expected_parent)
{
    for (auto j = pos; j < parts.size(); ++j)
    {
        if (!span_safe(parts, j, j))
        {
            return missing;
        }
        if (one_of(part_text(parts, j), {"(", "[", "{"}) && parts[j].match != missing)
        {
            const auto close = parts[j].match;
            if (!block_unexcluded(parts, j, close))
            {
                return missing;
            }
            j = close;
            continue;
        }
        if (parts[j].parent == expected_parent)
        {
            if (part_text(parts, j) == ";")
            {
                return j;
            }
            if (part_text(parts, j) == "}" || part_text(parts, j) == "else")
            {
                return missing;
            }
        }
    }
    return missing;
}

std::optional<std::size_t> find_keyword_statement_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t pos,
    std::size_t expected_parent,
    unsigned depth
)
{
    const auto tok = part_text(parts, pos);
    if (tok == "if")
    {
        return find_if_end(parts, language, pos, expected_parent, depth);
    }
    if (one_of(tok, {"for", "while", "switch"}))
    {
        return find_loop_or_switch_end(parts, language, pos, expected_parent, depth);
    }
    if (tok == "do")
    {
        return find_do_end(parts, language, pos, expected_parent, depth);
    }
    if (tok == "try")
    {
        return find_try_end(parts, pos, expected_parent);
    }
    return {};
}
}
bool block_unexcluded(const std::vector<Part>& parts, std::size_t first, std::size_t last)
{
    for (auto k = first; k <= last; ++k)
    {
        if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper)
        {
            return false;
        }
    }
    return true;
}

std::size_t find_statement_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t pos,
    std::size_t expected_parent,
    unsigned depth
)
{
    if (depth > 128 || pos >= parts.size())
    {
        return missing;
    }
    pos = skip_statement_prefixes(parts, pos, expected_parent);
    if (pos == missing || !span_safe(parts, pos, pos))
    {
        return missing;
    }
    const auto tok = part_text(parts, pos);
    if (tok == ";")
    {
        return pos;
    }
    if (tok == "{")
    {
        return find_compound_end(parts, pos, expected_parent);
    }
    if (const auto kw_end = find_keyword_statement_end(parts, language, pos, expected_parent, depth))
    {
        return *kw_end;
    }
    return find_simple_statement_end(parts, pos, expected_parent);
}
}
