#include "core/syntax/PreprocessorScope.h"

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <utility>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
bool is_cpp_guard(const std::vector<std::string_view>& words)
{
    constexpr std::array ifdef_cpp = {"ifdef"sv, "__cplusplus"sv};
    constexpr std::array if_cpp = {"if"sv, "defined"sv, "("sv, "__cplusplus"sv, ")"sv};
    constexpr std::array if_cpp_no_parens = {"if"sv, "defined"sv, "__cplusplus"sv};
    return std::ranges::equal(words, ifdef_cpp) || std::ranges::equal(words, if_cpp)
        || std::ranges::equal(words, if_cpp_no_parens);
}

bool is_endif_directive(const LayoutContext& ctx, std::size_t index)
{
    if (index >= ctx.parts.size() || ctx.parts[index].token.kind != Kind::directive)
    {
        return false;
    }
    const auto body = directive_body(part_text(ctx.parts, index));
    const auto words = directive_words(body, ctx.language);
    return words.size() == 1 && words.front() == "endif";
}
struct LinkageOpening
{
    std::size_t index;
    std::vector<std::size_t> branch_path;
};

struct LinkageState
{
    std::vector<LinkageOpening> openings;
    std::vector<std::size_t> branch_path;
    std::vector<std::pair<std::size_t, std::size_t>> pairs;
};
bool try_match_linkage_brace(
    const LayoutContext& ctx,
    LinkageState& state,
    std::size_t& i,
    const std::vector<std::string_view>& words
)
{
    if (!is_cpp_guard(words))
    {
        return false;
    }
    if (part_text(ctx.parts, i + 1) == "extern" && part_text(ctx.parts, i + 2) == "\"C\"" && part_text(ctx.parts, i
        + 3) == "{" && is_endif_directive(ctx, i + 4))
    {
        state.openings.push_back({i + 3, state.branch_path});
        i += 4;
        return true;
    }
    if (part_text(ctx.parts, i + 1) == "}" && is_endif_directive(ctx, i + 2) && !state.openings.empty()
        && state.openings.back().branch_path == state.branch_path)
    {
        state.pairs.emplace_back(state.openings.back().index, i + 1);
        state.openings.pop_back();
        i += 2;
        return true;
    }
    return false;
}

void step_linkage_directive(
    const LayoutContext& ctx,
    LinkageState& state,
    std::size_t& i,
    const std::vector<std::string_view>& words
)
{
    if (try_match_linkage_brace(ctx, state, i, words))
    {
        return;
    }
    const auto word = words.empty() ? ""sv : words.front();
    if (one_of(word, {"if", "ifdef", "ifndef"}))
    {
        state.branch_path.push_back(i);
    }
    else if (!state.branch_path.empty() && one_of(word, {"else", "elif"}))
    {
        state.branch_path.back() = i;
    }
    else if (!state.branch_path.empty() && word == "endif")
    {
        state.branch_path.pop_back();
    }
}

bool validate_branch_state(const LayoutContext& ctx, const Branch& state, const std::vector<std::size_t>& stack)
{
    for (const auto index : stack)
    {
        if (std::find(state.incoming.begin(), state.incoming.end(), index) == state.incoming.end())
        {
            return false;
        }
    }
    if (state.saw_alternative && state.outgoing != stack)
    {
        return false;
    }
    for (std::size_t i = 0; i < state.incoming.size(); ++i)
    {
        if (ctx.parts[state.incoming[i]].active_case != state.active_cases[i])
        {
            return false;
        }
    }
    return true;
}

bool freeze_unclosed_branch_delims(LayoutContext& ctx, const Branch& state, std::size_t stack_size)
{
    for (std::size_t k = stack_size; k < state.incoming.size(); ++k)
    {
        if (!one_of(part_text(ctx.parts, state.incoming[k]), {"(", "["}))
        {
            return false;
        }
        ctx.parts[state.incoming[k]].frozen = true;
    }
    return true;
}

bool handle_endif_branch(LayoutContext& ctx, Branch& state, const std::vector<std::size_t>& stack)
{
    if (state.incoming == stack)
    {
        return true;
    }
    if (!state.saw_else || state.outgoing != stack || stack.size() >= state.incoming.size())
    {
        return false;
    }
    for (std::size_t k = 0; k < stack.size(); ++k)
    {
        if (stack[k] != state.incoming[k])
        {
            return false;
        }
    }
    return freeze_unclosed_branch_delims(ctx, state, stack.size());
}

void push_pp_branch(
    const LayoutContext& ctx,
    std::vector<Branch>& branches,
    const std::vector<std::size_t>& stack,
    unsigned depth
)
{
    Branch state{{}, {}, {}, depth};
    state.incoming = stack;
    for (const auto index : stack)
    {
        state.active_cases.push_back(ctx.parts[index].active_case);
    }
    branches.push_back(std::move(state));
}

bool advance_pp_branch(
    LayoutContext& ctx,
    std::string_view word,
    std::vector<Branch>& branches,
    std::vector<std::size_t>& stack,
    unsigned& depth
)
{
    if (one_of(word, {"if", "ifdef", "ifndef"}))
    {
        if (ctx.first_off != missing)
        {
            return false;
        }
        push_pp_branch(ctx, branches, stack, depth);
        return true;
    }
    if (!one_of(word, {"elif", "else", "endif"}))
    {
        return true;
    }
    if (branches.empty() || ctx.first_off != missing || !validate_branch_state(ctx, branches.back(), stack))
    {
        return false;
    }
    auto& state = branches.back();
    if (word == "endif")
    {
        if (!handle_endif_branch(ctx, state, stack))
        {
            return false;
        }
        branches.pop_back();
        return true;
    }
    if (state.saw_else)
    {
        return false;
    }
    state.saw_else = word == "else";
    state.saw_alternative = true;
    state.outgoing = stack;
    stack = state.incoming;
    depth = state.depth;
    return true;
}

bool is_line_sensitive_directive(std::string_view current, std::string_view body, std::string_view word)
{
    if (word == "line" || (!word.empty() && word.front() >= '0' && word.front() <= '9'))
    {
        return true;
    }
    return current.find("__LINE__") != current.npos || body.find("__LINE__") != body.npos
        || body.find("__builtin_LINE") != body.npos;
}
}
void mark_linkage_wrappers(LayoutContext& ctx)
{
    LinkageState state;
    for (std::size_t i = 0; i < ctx.parts.size(); ++i)
    {
        if (ctx.parts[i].token.kind != Kind::directive)
        {
            continue;
        }
        const auto body = directive_body(part_text(ctx.parts, i));
        const auto words = directive_words(body, ctx.language);
        const auto word = words.empty() ? ""sv : words.front();
        if (one_of(word, {"define", "undef", "pragma"}) && body.find("__cplusplus") != body.npos)
        {
            return;
        }
        step_linkage_directive(ctx, state, i, words);
    }
    for (const auto& [open, close] : state.pairs)
    {
        ctx.parts[open - 2].linkage_token = true;
        ctx.parts[open - 1].linkage_token = true;
        ctx.parts[open].linkage_token = true;
        ctx.parts[close].linkage_token = true;
        ctx.parts[open].linkage_mate = close;
        ctx.parts[close].linkage_mate = open;
    }
}

std::string_view handle_off_on_marker(
    LayoutContext
        & ctx,
    std::size_t i,
    std::string_view marker_text,
    std::string_view previous,
    const std::vector<std::size_t>& stack
)
{
    ctx.parts[i].frozen = true;
    ctx.parts[i].excluded = true;
    if (marker_text == "// cstyle:off")
    {
        if (ctx.first_off != missing)
        {
            return "nested cstyle:off marker";
        }
        if (!one_of(previous, {"", "{", "}", ";"}))
        {
            return "excluded region starts inside a statement";
        }
        ctx.first_off = i;
        ctx.frozen_stack = stack;
        return {};
    }
    if (ctx.first_off == missing)
    {
        return "unmatched cstyle:on marker";
    }
    if (ctx.frozen_stack != stack)
    {
        return "excluded region changes enclosing delimiters";
    }
    if (!one_of(previous, {"", "{", "}", ";"}))
    {
        return "excluded region ends inside a statement";
    }
    ctx.first_off = missing;
    return {};
}

std::string_view handle_directive_token(
    LayoutContext & ctx,
    std::size_t i,
    std::vector<Branch>& branches,
    std::vector<std::size_t>& stack,
    unsigned& depth
)
{
    const auto current = part_text(ctx.parts, i);
    const auto body = directive_body(current);
    const auto words = directive_words(body, ctx.language);
    const auto word = words.empty() ? ""sv : words.front();
    if (current.find("R\"") != current.npos)
    {
        return "raw literal in preprocessing directive is unsupported";
    }
    const unsigned opening_depth = static_cast<unsigned>(branches.size());
    if (!advance_pp_branch(ctx, word, branches, stack, depth))
    {
        return "conditional preprocessing branches have incompatible scope";
    }
    const bool is_closing_branch = one_of(word, {"elif", "else", "endif"});
    ctx.parts[i].pp_depth = is_closing_branch ? (opening_depth ? opening_depth - 1 : 0) : opening_depth;
    if (is_closing_branch)
    {
        ctx.parts[i].indent = depth;
    }
    if (is_line_sensitive_directive(current, body, word))
    {
        ctx.line_sensitive = true;
    }
    return {};
}
}
