#include "core/syntax/MacroAnalysis.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
bool is_upper_macro_name(std::string_view name)
{
    if (name.empty())
    {
        return false;
    }
    bool has_upper = false;
    for (const char c : name)
    {
        if (c >= 'A' && c <= 'Z')
        {
            has_upper = true;
        }
        else if (!(c >= '0' && c <= '9') && c != '_')
        {
            return false;
        }
    }
    return has_upper;
}

std::optional<std::string> replace_pair_word(std::string_view name, std::string_view from, std::string_view to)
{
    for (std::size_t pos = 0;(pos = name.find(from, pos)) != name.npos; pos += from.size())
    {
        const bool left_ok = pos == 0 || name[pos - 1] == '_';
        const std::size_t after = pos + from.size();
        const bool right_ok = after == name.size() || name[after] == '_';
        if (left_ok && right_ok)
        {
            std::string result(name.substr(0, pos));
            result.append(to);
            result.append(name.substr(after));
            return result;
        }
    }
    return {};
}

std::optional<std::string> paired_end_name(std::string_view name)
{
    if (!is_upper_macro_name(name))
    {
        return {};
    }
    constexpr std::array pairs = {
        std::pair{"BEGIN"sv, "END"sv},
        std::pair{"ENTER"sv, "EXIT"sv},
        std::pair{"OPEN"sv, "CLOSE"sv},
    };
    for (const auto& [from, to] : pairs)
    {
        if (auto swapped = replace_pair_word(name, from, to))
        {
            return swapped;
        }
    }
    return {};
}

std::size_t skip_macro_param_list(const std::vector<std::string_view>& words)
{
    std::size_t idx = 2;
    unsigned paren_depth = 0;
    for (; idx < words.size(); ++idx)
    {
        if (words[idx] == "(")
        {
            ++paren_depth;
        }
        else if (words[idx] == ")" && --paren_depth == 0)
        {
            return idx + 1;
        }
    }
    return missing;
}

bool has_balanced_macro_braces(const std::vector<std::string_view>& words, std::size_t idx)
{
    int brace_depth = 0;
    bool saw_brace = false;
    for (; idx < words.size(); ++idx)
    {
        if (words[idx] == "{")
        {
            ++brace_depth;
            saw_brace = true;
        }
        else if (words[idx] == "}" && --brace_depth < 0)
        {
            return false;
        }
    }
    return saw_brace && brace_depth == 0;
}

bool stmt_macro_definition(const std::vector<std::string_view>& words)
{
    if (words.size() < 3)
    {
        return false;
    }
    if (words.back() == ";")
    {
        return true;
    }
    if (words.back() != "}" || words[2] != "(")
    {
        return false;
    }
    const auto body_idx = skip_macro_param_list(words);
    return body_idx != missing && has_balanced_macro_braces(words, body_idx);
}
struct OpenMacro
{
    std::size_t index;
    std::string expected_end;
    std::vector<std::size_t> branch_path;
    std::vector<std::string_view> delim_stack;
};

struct MacroScanState
{
    std::vector<OpenMacro> openings;
    std::vector<std::vector<std::string_view>> branch_delims;
    std::vector<std::size_t> branch_path;
    std::vector<std::string_view> delim_stack;
    bool is_open_macro(std::size_t idx) const
    {
        return std::any_of(openings.begin(), openings.end(), [&](const OpenMacro& item)
        {
            return item.index == idx;
        });
    }
};
std::size_t next_non_trivia(const LayoutContext& ctx, std::size_t idx)
{
    while (idx < ctx.parts.size() && (comment(ctx.parts[idx]) || ctx.parts[idx].token.kind == Kind::directive
        || ctx.parts[idx].token.kind == Kind::bom))
    {
        ++idx;
    }
    return idx;
}

std::size_t prev_non_trivia(const LayoutContext& ctx, const MacroScanState& state, std::size_t idx)
{
    while (idx > 0)
    {
        --idx;
        const auto& part = ctx.parts[idx];
        if (!comment(part) && part.token.kind != Kind::directive && part.token.kind != Kind::bom && !part.linkage_token
            && !part.macro_wrapper && !state.is_open_macro(idx))
        {
            return idx;
        }
    }
    return missing;
}

bool ends_stmt_macro_call(const LayoutContext& ctx, const MacroScanState& state, std::size_t close_paren)
{
    unsigned paren_depth = 1;
    auto j = close_paren;
    while (paren_depth > 0 && (j = prev_non_trivia(ctx, state, j)) != missing)
    {
        const auto tok = part_text(ctx.parts, j);
        if (tok == ")")
        {
            ++paren_depth;
        }
        else if (tok == "(")
        {
            --paren_depth;
        }
    }
    if (j == missing || paren_depth != 0)
    {
        return false;
    }
    const auto name = prev_non_trivia(ctx, state, j);
    return name != missing && std::find(ctx.stmt_macros.begin(), ctx.stmt_macros.end(), part_text(ctx.parts, name))
        != ctx.stmt_macros.end();
}

bool is_boundary_macro(const LayoutContext& ctx, const MacroScanState& state, std::size_t i)
{
    if (ctx.parts[i].token.kind != Kind::identifier || ctx.parts[i].linkage_token)
    {
        return false;
    }
    const auto prev = prev_non_trivia(ctx, state, i);
    const auto prev_tok = part_text(ctx.parts, prev);
    if (prev != missing && !one_of(prev_tok, {";", "{", "}"}) && !(prev_tok == ")"
        && ends_stmt_macro_call(ctx, state, prev)))
    {
        return false;
    }
    const auto next = next_non_trivia(ctx, i + 1);
    const auto next_tok = part_text(ctx.parts, next);
    if (next < ctx.parts.size()
        && !one_of(
            next_tok,
            {
                ";",
                "{",
                "}",
                "namespace",
                "class",
                "struct",
                "union",
                "enum",
                "template",
                "using",
                "typedef",
                "extern",
                "inline",
                "static",
                "constexpr",
                "consteval",
                "virtual",
                "friend",
                "public",
                "private",
                "protected"
            }
        ) && ctx.parts[next].token.kind != Kind::identifier)
    {
        return false;
    }
    return !one_of(next_tok, {"(", "[", "=", ",", ".", "->", "::", "<", ">"});
}

void advance_macro_directive(const LayoutContext& ctx, MacroScanState& state, std::size_t i)
{
    const auto body = directive_body(part_text(ctx.parts, i));
    const auto words = directive_words(body, ctx.language);
    const auto word = words.empty() ? ""sv : words.front();
    if (one_of(word, {"if", "ifdef", "ifndef"}))
    {
        state.branch_delims.push_back(state.delim_stack);
        state.branch_path.push_back(i);
    }
    else if (!state.branch_delims.empty() && one_of(word, {"else", "elif"}))
    {
        state.delim_stack = state.branch_delims.back();
        state.branch_path.back() = i;
    }
    else if (!state.branch_delims.empty() && word == "endif")
    {
        state.branch_delims.pop_back();
        state.branch_path.pop_back();
    }
}

bool step_paired_macro_delims(MacroScanState& state, std::string_view current)
{
    if (one_of(current, {"(", "[", "{"}))
    {
        state.delim_stack.push_back(current);
        return true;
    }
    if (one_of(current, {")", "]", "}"}))
    {
        if (!state.delim_stack.empty())
        {
            state.delim_stack.pop_back();
        }
        return true;
    }
    return false;
}

void step_paired_macro_candidate(LayoutContext& ctx, MacroScanState& state, std::size_t i, std::string_view current)
{
    if (auto expected = paired_end_name(current))
    {
        state.openings.push_back({i, std::move(*expected), state.branch_path, state.delim_stack});
        return;
    }
    if (state.openings.empty() || current != state.openings.back().expected_end)
    {
        return;
    }
    if (state.openings.back().branch_path == state.branch_path && state.openings.back().delim_stack
        == state.delim_stack)
    {
        ctx.parts[state.openings.back().index].macro_wrapper = true;
        ctx.parts[i].macro_wrapper = true;
        state.openings.pop_back();
    }
}
}
void collect_macros(LayoutContext& ctx)
{
    for (const auto& part : ctx.parts)
    {
        if (part.token.kind != Kind::directive)
        {
            continue;
        }
        const auto body = directive_body(part.text);
        const auto words = directive_words(body, ctx.language);
        if (words.size() >= 2 && words.front() == "define")
        {
            ctx.macros.emplace_back(words[1]);
            if (stmt_macro_definition(words))
            {
                ctx.stmt_macros.emplace_back(words[1]);
            }
        }
    }
}

void mark_paired_macros(LayoutContext& ctx)
{
    MacroScanState state;
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (ctx.parts[i].linkage_token)
        {
            continue;
        }
        if (ctx.parts[i].token.kind == Kind::directive)
        {
            advance_macro_directive(ctx, state, i);
            continue;
        }
        const auto current = part_text(ctx.parts, i);
        if (step_paired_macro_delims(state, current))
        {
            continue;
        }
        const bool inside_paren = std::any_of(state.delim_stack.begin(), state.delim_stack.end(), [](std::string_view d)
        {
            return d == "(" || d == "[";
        });
        if (!inside_paren && is_boundary_macro(ctx, state, i))
        {
            step_paired_macro_candidate(ctx, state, i, current);
        }
    }
}

void freeze_macro_invocations(LayoutContext& ctx)
{
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (std::find(ctx.macros.begin(), ctx.macros.end(), part_text(ctx.parts, i)) == ctx.macros.end())
        {
            continue;
        }
        auto open = i + 1;
        while (open < ctx.parts.size() && (comment(ctx.parts[open]) || ctx.parts[open].token.kind == Kind::directive))
        {
            ++open;
        }
        if (part_text(ctx.parts, open) != "(")
        {
            continue;
        }
        const auto close = ctx.parts[open].match;
        for (auto j = i + 1; j <= close; ++j)
        {
            ctx.parts[j].frozen = true;
        }
        i = close;
    }
}
}
