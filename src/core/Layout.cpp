#include "CommentReflow.h"
#include "Lexer.h"
#include "Text.h"

#include <algorithm>
#include <array>
#include <limits>
#include <optional>
#include <utility>

namespace cstyle
{
namespace
{
using detail::columns;
using detail::is_horiz;
using detail::is_space_or_eol;
using detail::Kind;
using detail::line_at;
using detail::line_starts;
using detail::Token;
using namespace std::literals;
constexpr auto missing = std::numeric_limits<std::size_t>::max();
enum class Scope
{
    none, function, control, type, enumeration, namespc, lambda, initializer, requires_body
};

enum class Role
{
    ordinary, binary, prefix, postfix, declarator
};

enum class Definition
{
    none, function, type
};

enum class ListKind
{
    template_parameters, template_arguments, function_parameters, call_arguments, constructor_initializers, base_classes, braced_initializers, enum_members
};

struct List
{
    ListKind kind;
    std::size_t close;
    std::vector<std::size_t> item_starts;
};

struct Part
{
    Token token;
    std::string_view text;
    std::size_t match = missing;
    std::size_t parent = missing;
    std::size_t angle_close = missing;
    Scope scope = Scope::none;
    Role role = Role::ordinary;
    unsigned indent = 0;
    unsigned pp_depth = 0;
    bool frozen = false;
    bool excluded = false;
    bool in_range = true;
    bool angle = false;
    bool template_head = false;
    bool label = false;
    bool switch_scope = false;
    bool active_case = false;
    bool unbraced = false;
    bool cast = false;
    bool linkage_token = false;
    bool macro_wrapper = false;
    bool ternary_operator = false;
    bool inheritance_colon = false;
    bool compact_brace = false;
    std::size_t linkage_mate = missing;
    Definition definition_start = Definition::none;
    Definition definition_end = Definition::none;
};
bool one_of(std::string_view value, std::initializer_list<std::string_view> choices)
{
    return std::find(choices.begin(), choices.end(), value) != choices.end();
}

bool has_line(std::string_view text)
{
    return text.find_first_of("\r\n") != text.npos;
}

bool comment(const Part& part)
{
    return part.token.kind == Kind::line_comment || part.token.kind == Kind::block_comment;
}

bool control(std::string_view text)
{
    return one_of(text, {"if", "for", "while", "switch", "catch", "__except"});
}

bool type_word(std::string_view text)
{
    return one_of(
        text,
        {
            "void",
            "bool",
            "char",
            "char8_t",
            "char16_t",
            "char32_t",
            "wchar_t",
            "int",
            "short",
            "long",
            "float",
            "double",
            "unsigned",
            "signed",
            "const",
            "volatile",
            "struct",
            "union",
            "enum",
            "class",
            "_Bool",
            "_Atomic",
            "auto",
            "decltype",
            "typename",
            "typedef",
            "static",
            "constexpr",
            "inline",
            "extern",
            "register",
            "mutable"
        }
    );
}

std::string directive_body(std::string_view text)
{
    text.remove_prefix(text.starts_with('%') ? 2 : 1);
    std::string result;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\\' && i + 1 < text.size() && has_line(text.substr(i + 1, 1)))
        {
            ++i;
            if (text.substr(i).starts_with("\r\n"))
            {
                ++i;
            }
        }
        else
        {
            result += text[i];
        }
    }
    return result;
}

std::vector<std::string_view> directive_words(std::string_view body, Language language)
{
    std::vector<std::string_view> words;
    for (const auto& token : detail::lex(body, language))
    {
        if (token.kind != Kind::whitespace && token.kind != Kind::block_comment && token.kind != Kind::line_comment)
        {
            words.push_back(token.spelling(body));
        }
    }
    return words;
}

bool block(Scope scope)
{
    return scope != Scope::none && scope != Scope::initializer;
}

std::size_t line_prefix(std::string_view bytes, std::size_t offset)
{
    while (offset != 0 && !has_line(bytes.substr(offset - 1, 1)))
    {
        --offset;
    }
    return offset;
}
struct Layout
{
    std::string_view source;
    Language language;
    const Settings& settings;
    std::vector<Part> parts;
    std::vector<std::optional<List>> classified_lists;
    std::size_t first_off = missing;
    std::vector<std::size_t> frozen_stack;
    std::vector<std::string> macros;
    std::vector<std::string> stmt_macros;
    std::vector<std::string_view> type_names;
    bool line_sensitive = false;
    bool trace = false;
    std::string_view explain_source;
    std::vector<std::pair<std::size_t, std::size_t>> explain_insertions;
    mutable std::vector<Explanation> explanations;
    void explain_at(std::size_t offset, std::string_view rule, std::string_view setting) const
    {
        if (!trace)
        {
            return;
        }
        auto mapped = offset;
        if (!explain_insertions.empty())
        {
            std::size_t cumulative = 0;
            bool resolved = false;
            for (const auto& [orig_off, len] : explain_insertions)
            {
                const auto new_start = orig_off + cumulative;
                if (offset < new_start)
                {
                    mapped = offset - cumulative;
                    resolved = true;
                    break;
                }
                if (offset < new_start + len)
                {
                    mapped = orig_off;
                    resolved = true;
                    break;
                }
                cumulative += len;
            }
            if (!resolved)
            {
                mapped = offset >= cumulative ? offset - cumulative : 0;
            }
        }
        const auto target_source = explain_source.empty() ? source : explain_source;
        const auto pos = detail::diagnostic(target_source, std::min(mapped, target_source.size()), "");
        for (const auto& existing : explanations)
        {
            if (existing.line == pos.line && existing.column == pos.column && existing.rule == rule && existing.setting
                == setting)
            {
                return;
            }
        }
        explanations.push_back({pos.line, pos.column, std::string(rule), std::string(setting)});
    }

    Result fail(std::size_t offset, std::string message) const
    {
        return {std::string(source), {detail::diagnostic(source, offset, std::move(message))}};
    }

    std::string_view text(std::size_t index) const
    {
        return index < parts.size() ? parts[index].text : ""sv;
    }

    std::string_view gap(std::size_t index) const
    {
        const auto begin = index == 0 ? 0 : parts[index - 1].token.end;
        const auto end = index == parts.size() ? source.size() : parts[index].token.begin;
        return source.substr(begin, end - begin);
    }

    bool marker(const Part& part) const
    {
        const auto begin = line_prefix(source, part.token.begin);
        return source.substr(begin, part.token.begin - begin).find_first_not_of(" \t") == source.npos;
    }

    std::size_t previous_code(std::size_t index) const
    {
        if (index > parts.size())
        {
            return missing;
        }
        while (index > 0)
        {
            --index;
            if (!parts[index].linkage_token && !parts[index].macro_wrapper && !comment(parts[index])
                && parts[index].token.kind != Kind::directive && parts[index].token.kind != Kind::bom)
            {
                return index;
            }
        }
        return missing;
    }

    std::size_t next_code(std::size_t index) const
    {
        while (++index < parts.size())
        {
            if (!parts[index].linkage_token && !parts[index].macro_wrapper && !comment(parts[index])
                && parts[index].token.kind != Kind::directive && parts[index].token.kind != Kind::bom)
            {
                return index;
            }
        }
        return missing;
    }

    std::size_t control_head(std::size_t close_paren) const
    {
        if (close_paren >= parts.size() || text(close_paren) != ")" || parts[close_paren].match == missing)
        {
            return missing;
        }
        auto head = previous_code(parts[close_paren].match);
        if (head != missing && language == Language::cpp && text(head) == "constexpr" && text(previous_code(head))
            == "if")
        {
            head = previous_code(head);
        }
        return head;
    }

    std::size_t angle_opener(std::size_t close) const
    {
        unsigned depth = 0;
        for (auto j = close; j != missing; j = previous_code(j))
        {
            const auto token = text(j);
            if (token == ">")
            {
                ++depth;
            }
            else if (token == ">>")
            {
                depth += 2;
            }
            else if (token == "<")
            {
                if (depth == 0)
                {
                    return missing;
                }
                if (--depth == 0)
                {
                    return j;
                }
            }
            else if (one_of(token, {")", "]"}) && parts[j].match != missing)
            {
                j = parts[j].match;
            }
            else if (one_of(token, {";", "{", "}", "(", "["}))
            {
                break;
            }
        }
        return missing;
    }

    Scope brace_scope(std::size_t i, std::size_t prior) const
    {
        while (prior != missing && text(prior) == "]")
        {
            const auto capture = parts[prior].match;
            if (capture != missing && capture + 1 < prior && text(capture + 1) == "[" && parts[capture + 1].match
                == prior - 1)
            {
                prior = previous_code(capture);
            }
            else
            {
                break;
            }
        }
        const auto previous = text(prior);
        const auto head = previous == ")" ? text(previous_code(parts[prior].match)) : ""sv;
        if (language == Language::cpp && parts[prior].token.kind == Kind::literal && text(previous_code(prior))
            == "extern" && (previous == "\"C++\"" || i + 1 >= parts.size() || parts[i + 1].token.kind
            != Kind::directive))
        {
            return Scope::namespc;
        }
        if (previous == ":" && parts[prior].label)
        {
            return Scope::control;
        }
        if (language == Language::cpp && one_of(head, {"decltype", "typeof", "__typeof__", "__typeof"})
            && text(previous_code(previous_code(parts[prior].match))) != "->")
        {
            return Scope::initializer;
        }
        if (language == Language::cpp && one_of(previous, {">", ">>"}) && one_of(text(parts[i].parent), {"(", "["}))
        {
            const auto angle = angle_opener(prior);
            const auto name = angle == missing ? missing : previous_code(angle);
            if (name != missing && parts[name].token.kind == Kind::identifier)
            {
                return Scope::initializer;
            }
        }
        const auto ctrl = previous == ")" ? control_head(prior) : missing;
        if ((ctrl != missing && control(text(ctrl))) || one_of(previous, {"else", "do", "try", "__try", "__finally"}))
        {
            return Scope::control;
        }
        if (previous == "{" && parts[prior].scope == Scope::initializer)
        {
            return Scope::initializer;
        }
        if (parts[i].parent != missing && parts[parts[i].parent].scope == Scope::requires_body
            && one_of(previous, {"{", ";"}))
        {
            return Scope::initializer;
        }
        if (one_of(previous, {"=", ",", "(", "[", "return", "co_return", "?", ":"}))
        {
            return Scope::initializer;
        }
        if (previous == "requires" || head == "requires")
        {
            return Scope::requires_body;
        }
        bool assignment = false;
        bool parameters = previous == ")";
        bool constructor_colon = false;
        Scope type = Scope::none;
        for (auto j = prior; j != missing; j = previous_code(j))
        {
            const auto value = text(j);
            if (j == parts[i].parent || one_of(value, {";", "{"}))
            {
                if (value == "{" && parts[j].scope == Scope::initializer)
                {
                    assignment = true;
                }
                break;
            }
            if (value == "," && (one_of(text(parts[i].parent), {"(", "["}) || (parts[i].parent != missing
                && parts[parts[i].parent].scope == Scope::initializer)))
            {
                assignment = true;
                break;
            }
            if (value == "}" && parts[j].scope != Scope::initializer && parts[j].scope != Scope::requires_body)
            {
                break;
            }
            if (value == "]")
            {
                const auto capture = parts[j].match;
                if (capture != missing && capture + 1 < j && text(capture + 1) == "[" && parts[capture + 1].match == j
                    - 1)
                {
                    j = capture;
                    continue;
                }
                const auto before = text(previous_code(capture));
                if (one_of(before, {"=", "(", "return", ",", "{", ";", "", "&&", "||", "?", ":", "!"}))
                {
                    return Scope::lambda;
                }
            }
            if (one_of(value, {"return", "co_return", "?"}) || (value == "throw" && !parameters))
            {
                assignment = true;
                break;
            }
            if (one_of(value, {">", ">>"}))
            {
                const auto angle = angle_opener(j);
                if (angle != missing)
                {
                    if (text(previous_code(angle)) == "template")
                    {
                        break;
                    }
                    j = angle;
                    continue;
                }
            }
            if (value == ":" && !parts[j].label)
            {
                constructor_colon = true;
            }
            if (value == "=" && text(previous_code(j)) != "operator")
            {
                assignment = true;
            }
            if (value == ")")
            {
                parameters = true;
            }
            if (value == "namespace")
            {
                return Scope::namespc;
            }
            if (value == "enum")
            {
                type = Scope::enumeration;
            }
            if (type == Scope::none && one_of(value, {"struct", "class", "union"}))
            {
                type = Scope::type;
            }
            if (one_of(value, {")", "]", "}"}) && parts[j].match != missing)
            {
                j = parts[j].match;
            }
        }
        if (language == Language::c && previous == ")" && type_word(text(parts[prior].match + 1))
            && one_of(head, {"return", "=", "(", ",", "[", "{", ":"}))
        {
            return Scope::initializer;
        }
        if (constructor_colon && previous == "}" && parts[prior].scope == Scope::initializer)
        {
            return Scope::function;
        }
        if (assignment && prior != missing && (parts[prior].token.kind == Kind::identifier
            || one_of(previous, {">", ">>"})))
        {
            return Scope::initializer;
        }
        if (constructor_colon && prior != missing && parts[prior].token.kind == Kind::identifier && parameters)
        {
            return Scope::initializer;
        }
        if (parameters && !assignment && (previous == ")"
            || one_of(previous, {"const", "noexcept", "override", "final", "&", "&&", "try", ">", ">>"}) || (prior
            != missing && parts[prior].token.kind == Kind::identifier)))
        {
            return Scope::function;
        }
        if (type != Scope::none)
        {
            return type;
        }
        if (language == Language::cpp && one_of(previous, {">", ">>"}))
        {
            const auto angle = angle_opener(prior);
            const auto name = angle == missing ? missing : previous_code(angle);
            if (name != missing && parts[name].token.kind == Kind::identifier && text(name) != "template")
            {
                return Scope::initializer;
            }
        }
        if (one_of(previous, {"{", ";", "}", ""}))
        {
            return parts[i].parent == missing ? Scope::none : Scope::control;
        }
        if (prior != missing && (parts[prior].token.kind == Kind::identifier || previous == "]"))
        {
            return Scope::initializer;
        }
        return Scope::none;
    }
    struct Branch
    {
        std::vector<std::size_t> incoming;
        std::vector<std::size_t> outgoing;
        std::vector<bool> active_cases;
        unsigned depth;
        bool saw_alternative = false;
        bool saw_else = false;
    };
    bool branch(std::string_view word, std::vector<Branch>& branches, std::vector<std::size_t>& stack, unsigned& depth)
    {
        if (one_of(word, {"if", "ifdef", "ifndef"}))
        {
            if (first_off != missing)
            {
                return false;
            }
            Branch state{{}, {}, {}, depth};
            state.incoming = stack;
            for (const auto index : stack)
            {
                state.active_cases.push_back(parts[index].active_case);
            }
            branches.push_back(std::move(state));
        }
        else if (one_of(word, {"elif", "else", "endif"}))
        {
            if (branches.empty() || first_off != missing)
            {
                return false;
            }
            auto& state = branches.back();
            // Matching the same openings keeps delimiter annotations valid on every path.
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
                if (parts[state.incoming[i]].active_case != state.active_cases[i])
                {
                    return false;
                }
            }
            if (word == "endif")
            {
                if (!state.saw_else && state.incoming != stack)
                {
                    return false;
                }
                if (state.incoming != stack)
                {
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
                    for (std::size_t k = stack.size(); k < state.incoming.size(); ++k)
                    {
                        const auto opener = text(state.incoming[k]);
                        if (!one_of(opener, {"(", "["}))
                        {
                            return false;
                        }
                        parts[state.incoming[k]].frozen = true;
                    }
                }
                branches.pop_back();
            }
            else
            {
                if (state.saw_else)
                {
                    return false;
                }
                state.saw_else = word == "else";
                state.saw_alternative = true;
                state.outgoing = stack;
                stack = state.incoming;
                depth = state.depth;
            }
        }
        return true;
    }

    void mark_linkage_wrappers()
    {
        constexpr std::array ifdef_cpp = {"ifdef"sv, "__cplusplus"sv};
        constexpr std::array if_cpp = {"if"sv, "defined"sv, "("sv, "__cplusplus"sv, ")"sv};
        constexpr std::array if_cpp_no_parens = {"if"sv, "defined"sv, "__cplusplus"sv};
        const auto for_cpp = [&](const auto& words)
        {
            return std::ranges::equal(words, ifdef_cpp) || std::ranges::equal(words, if_cpp)
                || std::ranges::equal(words, if_cpp_no_parens);
        };
        const auto endif = [&](std::size_t index)
        {
            if (index >= parts.size() || parts[index].token.kind != Kind::directive)
            {
                return false;
            }
            const auto body = directive_body(text(index));
            const auto words = directive_words(body, language);
            return words.size() == 1 && words.front() == "endif";
        };
        struct Opening
        {
            std::size_t index;
            std::vector<std::size_t> branch_path;
        };
        std::vector<Opening> openings;
        std::vector<std::size_t> branch_path;
        std::vector<std::pair<std::size_t, std::size_t>> pairs;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (parts[i].token.kind != Kind::directive)
            {
                continue;
            }
            const auto body = directive_body(text(i));
            const auto words = directive_words(body, language);
            const auto word = words.empty() ? ""sv : words.front();
            if (one_of(word, {"define", "undef", "pragma"}) && body.find("__cplusplus") != body.npos)
            {
                return;
            }
            if (for_cpp(words) && text(i + 1) == "extern" && text(i + 2) == "\"C\"" && text(i + 3) == "{" && endif(
                i + 4
            ))
            {
                openings.push_back({i + 3, branch_path});
                i += 4;
            }
            else if (for_cpp(words) && text(i + 1) == "}" && endif(i + 2) && !openings.empty()
                && openings.back().branch_path == branch_path)
            {
                pairs.emplace_back(openings.back().index, i + 1);
                openings.pop_back();
                i += 2;
            }
            else if (one_of(word, {"if", "ifdef", "ifndef"}))
            {
                branch_path.push_back(i);
            }
            else if (!branch_path.empty() && one_of(word, {"else", "elif"}))
            {
                branch_path.back() = i;
            }
            else if (!branch_path.empty() && word == "endif")
            {
                branch_path.pop_back();
            }
        }
        for (const auto& [open, close] : pairs)
        {
            parts[open - 2].linkage_token = true;
            parts[open - 1].linkage_token = true;
            parts[open].linkage_token = true;
            parts[close].linkage_token = true;
            parts[open].linkage_mate = close;
            parts[close].linkage_mate = open;
        }
    }

    static std::optional<std::string> paired_end_name(std::string_view name)
    {
        if (name.empty())
        {
            return {};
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
                return {};
            }
        }
        if (!has_upper)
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
        }
        return {};
    }

    static bool stmt_macro_definition(const std::vector<std::string_view>& words)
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
                ++idx;
                break;
            }
        }
        if (paren_depth != 0)
        {
            return false;
        }
        int brace_depth = 0;
        bool saw_brace = false;
        for (; idx < words.size(); ++idx)
        {
            if (words[idx] == "{")
            {
                ++brace_depth;
                saw_brace = true;
            }
            else if (words[idx] == "}")
            {
                if (--brace_depth < 0)
                {
                    return false;
                }
            }
        }
        return saw_brace && brace_depth == 0;
    }

    void collect_macros()
    {
        for (const auto& part : parts)
        {
            if (part.token.kind != Kind::directive)
            {
                continue;
            }
            const auto body = directive_body(part.text);
            const auto words = directive_words(body, language);
            if (words.size() >= 2 && words.front() == "define")
            {
                macros.emplace_back(words[1]);
                if (stmt_macro_definition(words))
                {
                    stmt_macros.emplace_back(words[1]);
                }
            }
        }
    }

    void mark_paired_macros()
    {
        struct OpenMacro
        {
            std::size_t index;
            std::string expected_end;
            std::vector<std::size_t> branch_path;
            std::vector<std::string_view> delim_stack;
        };
        std::vector<OpenMacro> openings;
        auto is_open_macro = [&](std::size_t idx)
        {
            return std::any_of(openings.begin(), openings.end(), [&](const OpenMacro& item)
            {
                return item.index == idx;
            });
        };
        auto next_non_trivia = [&](std::size_t idx)
        {
            while (idx < parts.size() && (comment(parts[idx]) || parts[idx].token.kind == Kind::directive
                || parts[idx].token.kind == Kind::bom))
            {
                ++idx;
            }
            return idx;
        };
        auto prev_non_trivia = [&](std::size_t idx)
        {
            while (idx > 0)
            {
                --idx;
                if (!comment(parts[idx]) && parts[idx].token.kind != Kind::directive && parts[idx].token.kind
                    != Kind::bom && !parts[idx].linkage_token && !parts[idx].macro_wrapper && !is_open_macro(idx))
                {
                    return idx;
                }
            }
            return missing;
        };
        auto ends_stmt_macro_call = [&](std::size_t close_paren)
        {
            unsigned paren_depth = 1;
            auto j = close_paren;
            while (paren_depth > 0 && (j = prev_non_trivia(j)) != missing)
            {
                if (text(j) == ")")
                {
                    ++paren_depth;
                }
                else if (text(j) == "(")
                {
                    --paren_depth;
                }
            }
            if (j == missing || paren_depth != 0)
            {
                return false;
            }
            const auto name = prev_non_trivia(j);
            return name != missing && std::find(stmt_macros.begin(), stmt_macros.end(), text(name))
                != stmt_macros.end();
        };
        auto boundary_macro = [&](std::size_t i)
        {
            if (parts[i].token.kind != Kind::identifier || parts[i].linkage_token)
            {
                return false;
            }
            const auto prev = prev_non_trivia(i);
            if (prev != missing && !one_of(text(prev), {";", "{", "}"}) && !(text(prev) == ")"
                && ends_stmt_macro_call(prev)))
            {
                return false;
            }
            const auto next = next_non_trivia(i + 1);
            if (next < parts.size() && !one_of(text(next), {";", "{", "}", "namespace", "class", "struct", "union",
                "enum", "template", "using", "typedef", "extern", "inline", "static", "constexpr", "consteval",
                "virtual", "friend", "public", "private", "protected"}) && parts[next].token.kind != Kind::identifier)
            {
                return false;
            }
            return !one_of(text(next), {"(", "[", "=", ",", ".", "->", "::", "<", ">"});
        };
        struct MacroBranch
        {
            std::vector<std::string_view> delims;
        };
        std::vector<MacroBranch> macro_branches;
        std::vector<std::size_t> branch_path;
        std::vector<std::string_view> delim_stack;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (parts[i].linkage_token)
            {
                continue;
            }
            if (parts[i].token.kind == Kind::directive)
            {
                const auto body = directive_body(text(i));
                const auto words = directive_words(body, language);
                const auto word = words.empty() ? ""sv : words.front();
                if (one_of(word, {"if", "ifdef", "ifndef"}))
                {
                    macro_branches.push_back({delim_stack});
                    branch_path.push_back(i);
                }
                else if (!macro_branches.empty() && one_of(word, {"else", "elif"}))
                {
                    delim_stack = macro_branches.back().delims;
                    branch_path.back() = i;
                }
                else if (!macro_branches.empty() && word == "endif")
                {
                    macro_branches.pop_back();
                    branch_path.pop_back();
                }
                continue;
            }
            const auto current = text(i);
            if (one_of(current, {"(", "[", "{"}))
            {
                delim_stack.push_back(current);
                continue;
            }
            if (one_of(current, {")", "]", "}"}))
            {
                if (!delim_stack.empty())
                {
                    delim_stack.pop_back();
                }
                continue;
            }
            const bool inside_paren = std::any_of(delim_stack.begin(), delim_stack.end(), [](std::string_view d)
            {
                return d == "(" || d == "[";
            });
            if (inside_paren || !boundary_macro(i))
            {
                continue;
            }
            if (auto expected = paired_end_name(current))
            {
                openings.push_back({i, std::move(*expected), branch_path, delim_stack});
                continue;
            }
            if (!openings.empty() && current == openings.back().expected_end && openings.back().branch_path
                == branch_path && openings.back().delim_stack == delim_stack)
            {
                parts[openings.back().index].macro_wrapper = true;
                parts[i].macro_wrapper = true;
                openings.pop_back();
            }
        }
    }

    std::string_view annotate()
    {
        mark_linkage_wrappers();
        collect_macros();
        mark_paired_macros();
        std::vector<std::size_t> stack;
        std::vector<Branch> branches;
        const auto problem = [&](std::string_view message, std::size_t i)
        {
            error = parts[i].token.begin;
            return message;
        };
        unsigned depth = 0;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            auto& part = parts[i];
            const auto current = part.text;
            const auto prior = previous_code(i);
            const auto previous = text(prior);
            part.parent = stack.empty() ? missing : stack.back();
            part.indent = depth;
            part.frozen = first_off != missing;
            part.excluded = part.frozen;
            if (part.linkage_token)
            {
                part.frozen = true;
                part.excluded = true;
                if (current == "}" && parts[part.linkage_mate].parent != part.parent)
                {
                    return problem("conditional linkage wrapper crosses a delimiter scope", i);
                }
                continue;
            }
            if (part.token.kind == Kind::invalid || part.token.kind == Kind::splice)
            {
                return problem("invalid token or unsupported escaped newline", i);
            }
            const auto marker_text = current.substr(0, current.find_last_not_of(" \t") + 1);
            if (part.token.kind == Kind::line_comment && one_of(marker_text, {"// cstyle:off", "// cstyle:on"})
                && marker(part))
            {
                part.frozen = true;
                part.excluded = true;
                if (marker_text == "// cstyle:off")
                {
                    if (first_off != missing)
                    {
                        return problem("nested cstyle:off marker", i);
                    }
                    if (!one_of(previous, {"", "{", "}", ";"}))
                    {
                        return problem("excluded region starts inside a statement", i);
                    }
                    first_off = i;
                    frozen_stack = stack;
                }
                else
                {
                    if (first_off == missing)
                    {
                        return problem("unmatched cstyle:on marker", i);
                    }
                    if (frozen_stack != stack)
                    {
                        return problem("excluded region changes enclosing delimiters", i);
                    }
                    if (!one_of(previous, {"", "{", "}", ";"}))
                    {
                        return problem("excluded region ends inside a statement", i);
                    }
                    first_off = missing;
                }
                continue;
            }
            if (part.token.kind == Kind::directive)
            {
                const auto body = directive_body(current);
                const auto words = directive_words(body, language);
                const auto word = words.empty() ? ""sv : words.front();
                if (current.find("R\"") != current.npos)
                {
                    return problem("raw literal in preprocessing directive is unsupported", i);
                }
                const unsigned opening_depth = static_cast<unsigned>(branches.size());
                if (!branch(word, branches, stack, depth))
                {
                    return problem("conditional preprocessing branches have incompatible scope", i);
                }
                part.pp_depth = one_of(word, {"elif", "else", "endif"}) ? (opening_depth ? opening_depth
                    - 1 : 0) : opening_depth;
                if (one_of(word, {"elif", "else", "endif"}))
                {
                    part.indent = depth;
                }
                if (word == "line" || (!word.empty() && word.front() >= '0' && word.front() <= '9')
                    || current.find("__LINE__") != current.npos || body.find("__LINE__") != body.npos
                    || body.find("__builtin_LINE") != body.npos)
                {
                    line_sensitive = true;
                }
                continue;
            }
            if (current == "__LINE__" || current == "__builtin_LINE")
            {
                line_sensitive = true;
            }
            if (part.token.kind == Kind::block_comment && (current.find("\\\n") != current.npos || current.find("\\\r")
                != current.npos))
            {
                return problem("escaped newline in block comment is unsupported", i);
            }
            if (one_of(current, {"#", "##", "%:", "%:%:", "<%", "%>", "<:", ":>"}))
            {
                return problem("unsupported preprocessing token or alternate delimiter", i);
            }
            if (one_of(current, {"(", "[", "{"}))
            {
                if (current == "{")
                {
                    part.scope = brace_scope(i, prior);
                    if (part.scope == Scope::none)
                    {
                        return problem("unclassified opening brace", i);
                    }
                    part.switch_scope = previous == ")" && text(previous_code(parts[prior].match)) == "switch";
                    depth += scope_indent(part);
                }
                stack.push_back(i);
            }
            else if (one_of(current, {")", "]", "}"}))
            {
                const auto open = current == ")" ? "(" : current == "]" ? "[" : "{";
                if (stack.empty() || text(stack.back()) != open)
                {
                    return problem("mismatched closing delimiter", i);
                }
                const auto start = stack.back();
                part.match = start;
                parts[start].match = i;
                part.scope = parts[start].scope;
                part.parent = parts[start].parent;
                stack.pop_back();
                if (current == "}")
                {
                    depth -= scope_indent(parts[start]);
                    if (parts[start].active_case && settings.indent_case_contents)
                    {
                        --depth;
                    }
                    part.indent = depth;
                    const bool macro_stmt = previous == ")" && parts[prior].match != missing && [&]()
                    {
                        const auto name = previous_code(parts[prior].match);
                        return name != missing && std::find(stmt_macros.begin(), stmt_macros.end(), text(name))
                            != stmt_macros.end();
                    }();
                    if (block(part.scope) && part.scope != Scope::enumeration && prior > start && prior != missing
                        && !macro_stmt && (!one_of(previous, {";", "{", "}"}) || (previous == "}" && parts[prior].scope
                        == Scope::initializer)))
                    {
                        return problem("incomplete statement before closing brace", i);
                    }
                }
            }
            if (part.parent != missing && text(part.parent) == "{")
            {
                auto& owner = parts[part.parent];
                if (owner.switch_scope && one_of(current, {"case", "default"}))
                {
                    if (owner.active_case && settings.indent_case_contents)
                    {
                        --depth;
                    }
                    owner.active_case = false;
                    part.indent = depth;
                }
                if (current == ":" && (owner.switch_scope || owner.scope == Scope::type))
                {
                    for (auto j = prior; j != missing && parts[j].parent == part.parent; j = previous_code(j))
                    {
                        if (one_of(text(j), {";", "{", "}", ":", "?"}))
                        {
                            break;
                        }
                        if (owner.switch_scope && one_of(text(j), {"case", "default"}))
                        {
                            part.label = true;
                            owner.active_case = true;
                            if (settings.indent_case_contents)
                            {
                                ++depth;
                            }
                            break;
                        }
                        if (j == prior && owner.scope == Scope::type
                            && one_of(text(j), {"public", "private", "protected"}))
                        {
                            part.label = true;
                            if (!settings.indent_access)
                            {
                                --parts[j].indent;
                            }
                            break;
                        }
                    }
                }
            }
        }
        if (!branches.empty())
        {
            return "unterminated conditional preprocessing";
        }
        if (first_off != missing)
        {
            return problem("unmatched cstyle:off marker", first_off);
        }
        if (!stack.empty())
        {
            return problem("unclosed delimiter", stack.back());
        }
        const auto last = previous_code(parts.size());
        if (last != missing && !parts[last].frozen && (text(last) != ";" && (text(last) != "}" || (parts[last].scope
            != Scope::function && parts[last].scope != Scope::namespc))))
        {
            return problem("incomplete statement at end of file", last);
        }
        mark_definitions();
        for (std::size_t i = 0; i + 1 < parts.size(); ++i)
        {
            if (one_of(text(i), {"class", "struct", "union", "enum", "typename"})
                && parts[i + 1].token.kind == Kind::identifier)
            {
                type_names.push_back(text(i + 1));
            }
            else if (language == Language::cpp && i + 2 < parts.size() && text(i) == "using" && parts[i + 1].token.kind
                == Kind::identifier && text(i + 2) == "=")
            {
                type_names.push_back(text(i + 1));
            }
        }
        mark_angles();
        for (std::size_t i = 1; i < parts.size(); ++i)
        {
            if (text(i - 1) != "template" || !parts[i].angle || parts[i].angle_close == missing)
            {
                continue;
            }
            const auto close = parts[i].angle_close;
            for (auto j = i + 1; j < close; ++j)
            {
                if (parts[j].angle_close != missing)
                {
                    j = parts[j].angle_close;
                }
                else if (one_of(text(j), {"(", "[", "{"}) && parts[j].match != missing)
                {
                    j = parts[j].match;
                }
                else if (parts[j].token.kind == Kind::identifier && one_of(text(j + 1), {",", ">", ">>", "="})
                    && parts[j - 1].token.kind == Kind::identifier)
                {
                    type_names.push_back(text(j));
                }
            }
        }
        mark_unbraced();
        mark_roles();
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (std::find(macros.begin(), macros.end(), text(i)) == macros.end())
            {
                continue;
            }
            auto open = i + 1;
            while (open < parts.size() && (comment(parts[open]) || parts[open].token.kind == Kind::directive))
            {
                ++open;
            }
            if (text(open) != "(")
            {
                continue;
            }
            const auto close = parts[open].match;
            for (auto j = i + 1; j <= close; ++j)
            {
                parts[j].frozen = true;
            }
            i = close;
        }
        mark_abstract_parameters();
        mark_ternaries();
        if (language == Language::cpp)
        {
            for (std::size_t i = 0; i < parts.size(); ++i)
            {
                if (text(i) != "{" || parts[i].scope != Scope::type)
                {
                    continue;
                }
                for (auto j = previous_code(i); j != missing && parts[j].parent
                    == parts[i].parent; j = previous_code(j))
                {
                    const auto current = text(j);
                    if (one_of(current, {";", "{"}) || parts[j].template_head)
                    {
                        break;
                    }
                    if (current == ":" && !parts[j].label)
                    {
                        parts[j].inheritance_colon = true;
                        break;
                    }
                    if (one_of(current, {")", "]", "}"}) && parts[j].match != missing)
                    {
                        j = parts[j].match;
                    }
                    else if (parts[j].angle && one_of(current, {">", ">>"}))
                    {
                        const auto open = angle_opener(j);
                        if (open != missing)
                        {
                            j = open;
                        }
                    }
                }
            }
        }
        classify_lists();
        mark_compact_bodies();
        const auto incomplete = incomplete_expression();
        if (incomplete != missing)
        {
            return problem("incomplete expression", incomplete);
        }
        return {};
    }

    unsigned scope_indent(const Part& part) const
    {
        if (part.scope == Scope::initializer)
        {
            return 0;
        }
        if (part.scope == Scope::namespc)
        {
            return settings.indent_namespaces;
        }
        if (part.switch_scope)
        {
            return settings.indent_cases;
        }
        return 1;
    }

    void mark_definitions()
    {
        for (std::size_t index = 0; index < parts.size(); ++index)
        {
            const auto& part = parts[index];
            if (part.linkage_token || part.text != "{" || (part.scope != Scope::function && part.scope != Scope::type
                && part.scope != Scope::enumeration))
            {
                continue;
            }
            const auto kind = part.scope == Scope::function ? Definition::function : Definition::type;
            auto start = index;
            for (auto j = index; j > 0;)
            {
                --j;
                const auto value = text(j);
                if (comment(parts[j]) || parts[j].token.kind == Kind::directive || parts[j].token.kind == Kind::bom
                    || one_of(value, {";", "{"}) || (value == "}" && parts[j].scope != Scope::initializer
                    && parts[j].scope != Scope::requires_body))
                {
                    break;
                }
                if (one_of(value, {")", "]", "}"}) && parts[j].match != missing)
                {
                    j = parts[j].match;
                }
                start = j;
            }
            auto end = part.match;
            if (kind == Definition::type)
            {
                if (text(end + 1) != ";")
                {
                    continue;
                }
                ++end;
            }
            parts[start].definition_start = kind;
            parts[end].definition_end = kind;
        }
    }

    bool template_candidate(std::size_t index) const
    {
        if (index == 0 || text(index) != "<")
        {
            return false;
        }
        const auto name = text(index - 1);
        if (one_of(name, {"template", "static_cast", "dynamic_cast", "reinterpret_cast", "const_cast"}))
        {
            return true;
        }
        if (parts[index - 1].token.kind != Kind::identifier
            || one_of(name, {"operator", "return", "co_return", "throw", "case"}))
        {
            return false;
        }
        if (text(index - 2) == "::" || (!name.empty() && name.front() >= 'A' && name.front() <= 'Z')
            || std::find(type_names.begin(), type_names.end(), name) != type_names.end())
        {
            return true;
        }
        unsigned depth = 1;
        bool type_evidence = false;
        for (auto j = index + 1; j < parts.size(); ++j)
        {
            const auto current = text(j);
            if (current == "<" && parts[j - 1].token.kind == Kind::identifier)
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
                    auto after = j + 1;
                    while (after < parts.size() && comment(parts[after]))
                    {
                        ++after;
                    }
                    if (after == parts.size())
                    {
                        return false;
                    }
                    const auto next = text(after);
                    return one_of(next, {";", ",", ")", "]", "}", "::", "{"}) || (type_evidence
                        && parts[after].token.kind == Kind::identifier);
                }
            }
            else if (one_of(current, {"(", "["}) && parts[j].match != missing)
            {
                if (current == "(")
                {
                    type_evidence = true;
                }
                j = parts[j].match;
            }
            else if (type_word(current) || current == "::")
            {
                type_evidence = true;
            }
            else if (current == "&&" && j + 1 < parts.size()
                && one_of(text(j + 1), {",", ">", ">>", ")", "const", "volatile", "..."}))
            {
                type_evidence = true;
            }
            else if (parts[j].token.kind == Kind::directive || comment(parts[j]))
            {
                continue;
            }
            else if (one_of(current, {";", "{", "}", ")", "]", "&&", "||", "?", ":"}))
            {
                return false;
            }
        }
        return false;
    }

    void mark_angles()
    {
        if (language != Language::cpp)
        {
            return;
        }
        for (std::size_t start = 0; start < parts.size(); ++start)
        {
            if (parts[start].angle || !template_candidate(start))
            {
                continue;
            }
            std::vector<std::size_t> angles{start};
            std::vector<std::size_t> openings{start};
            std::vector<std::pair<std::size_t, std::size_t>> matches;
            unsigned depth = 1;
            bool jumped_group = false;
            for (auto j = start + 1; j < parts.size(); ++j)
            {
                const auto current = text(j);
                if (current == "<" && j > 0 && parts[j - 1].token.kind == Kind::identifier)
                {
                    angles.push_back(j);
                    openings.push_back(j);
                    ++depth;
                }
                else if (current == ">" || current == ">>")
                {
                    const unsigned closes = current == ">" ? 1 : 2;
                    if (depth < closes)
                    {
                        break;
                    }
                    angles.push_back(j);
                    for (unsigned count = 0; count < closes; ++count)
                    {
                        matches.emplace_back(openings.back(), j);
                        openings.pop_back();
                    }
                    depth -= closes;
                    if (depth == 0)
                    {
                        const auto prior = text(previous_code(start - 1));
                        if (one_of(prior, {"return", "co_return", "throw", "="}) && j + 1 < parts.size() && (parts[j
                            + 1].token.kind == Kind::identifier || parts[j + 1].token.kind == Kind::number))
                        {
                            break;
                        }
                        for (const auto angle : angles)
                        {
                            parts[angle].angle = true;
                        }
                        for (const auto& [open, close] : matches)
                        {
                            parts[open].angle_close = close;
                        }
                        parts[j].template_head = text(start - 1) == "template";
                        if (!jumped_group)
                        {
                            start = j;
                        }
                        break;
                    }
                }
                else if (one_of(current, {"(", "["}) && parts[j].match != missing)
                {
                    jumped_group = true;
                    j = parts[j].match;
                }
                else if (parts[j].token.kind == Kind::directive || comment(parts[j]))
                {
                    continue;
                }
                else if (one_of(current, {";", "{", "}", ")", "]"}))
                {
                    break;
                }
            }
        }
    }

    void mark_unbraced()
    {
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            const auto current = text(i);
            const auto head = current == ")" ? control_head(i) : missing;
            if (!one_of(current, {"else", "do"}) && (head == missing || !control(text(head))))
            {
                continue;
            }
            const auto start = i + 1;
            const auto next = text(start);
            if (start == parts.size() || one_of(next, {"{", ";", "}", "else"}) || (current == "else" && next == "if")
                || comment(parts[start]) || parts[start].token.kind == Kind::directive)
            {
                continue;
            }
            parts[start].unbraced = true;
            for (auto j = start; j < parts.size(); ++j)
            {
                if (parts[j].token.kind == Kind::directive || text(j) == "}")
                {
                    break;
                }
                ++parts[j].indent;
                if (parts[j].parent == parts[start].parent && text(j) == ";")
                {
                    break;
                }
                if (text(j) == "{" && parts[j].match != missing)
                {
                    const auto close = parts[j].match;
                    for (++j; j <= close; ++j)
                    {
                        ++parts[j].indent;
                    }
                    break;
                }
            }
        }
    }

    bool qualified_type(std::size_t index) const
    {
        // At a declaration start, qualified names and known types are useful evidence
        // without a symbol table. Stop once the segment has expression punctuation.
        const auto parent = parts[index].parent;
        bool evidence = false;
        for (auto i = index; i > 0;)
        {
            --i;
            if (parts[i].parent != parent || one_of(text(i), {",", ";", "{", "}"}))
            {
                return evidence;
            }
            if (parts[i].angle)
            {
                continue;
            }
            if (text(i) == "::")
            {
                evidence = true;
                continue;
            }
            if (parts[i].token.kind != Kind::identifier && parts[i].role != Role::declarator)
            {
                return false;
            }
            if (one_of(text(i), {"return", "co_return", "throw", "case", "delete", "new"}))
            {
                return false;
            }
        }
        return evidence;
    }

    std::size_t incomplete_expression() const
    {
        for (std::size_t i = 0; i + 1 < parts.size(); ++i)
        {
            if (parts[i].frozen || parts[i].label || parts[i].role != Role::binary || text(i) == ":")
            {
                continue;
            }
            auto next = i + 1;
            while (next < parts.size() && comment(parts[next]))
            {
                ++next;
            }
            if (one_of(text(next), {";", "}", "]"}) || (text(next) == ")" && !one_of(text(i), {"<", ">"})))
            {
                return i;
            }
        }
        return missing;
    }

    bool cast_position(std::size_t open, std::size_t close) const
    {
        const auto before = previous_code(open);
        if (before != missing && parts[before].role != Role::binary && parts[before].role != Role::prefix
            && !one_of(text(before), {"return", "co_return", "throw", "(", "[", ",", "?", ":"}))
        {
            return false;
        }
        const auto after = close + 1;
        return after < parts.size() && (parts[after].token.kind == Kind::identifier || parts[after].token.kind
            == Kind::number || parts[after].token.kind == Kind::literal
            || one_of(text(after), {"(", "-", "+", "!", "~", "*", "&", "++", "--"}));
    }

    bool abstract_pointer(std::size_t i) const
    {
        const auto open = parts[i].parent;
        if (open == missing || text(open) != "(" || parts[open].match == missing)
        {
            return false;
        }
        const auto close = parts[open].match;
        const auto before = previous_code(open);
        const bool type_op = before != missing && one_of(text(before), {"sizeof", "alignof", "_Alignof"});
        if (!type_op && !cast_position(open, close))
        {
            return false;
        }
        const auto first = text(open + 1);
        if (parts[open + 1].token.kind != Kind::identifier && !type_word(first))
        {
            return false;
        }
        bool saw_star = false;
        for (auto j = open + 1; j < close; ++j)
        {
            const auto t = text(j);
            if (one_of(t, {"*", "&", "&&"}))
            {
                saw_star = true;
            }
            else if (saw_star && !one_of(t, {"const", "volatile", "restrict", "__restrict", "__restrict__"}))
            {
                return false;
            }
            else if (!saw_star && parts[j].token.kind != Kind::identifier && !type_word(t) && t != "::"
                && !parts[j].angle)
            {
                return false;
            }
        }
        return saw_star;
    }

    bool cast_end(std::size_t close) const
    {
        const auto open = parts[close].match;
        if (!cast_position(open, close) || open + 1 == close)
        {
            return false;
        }
        if (type_word(text(open + 1)))
        {
            for (auto j = open + 2; j < close; ++j)
            {
                if (!type_word(text(j)) && parts[j].role != Role::declarator)
                {
                    return false;
                }
            }
            return true;
        }
        return open + 2 < close && abstract_pointer(close - 1);
    }

    void mark_roles()
    {
        bool declaration = false;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            auto& part = parts[i];
            if (part.token.kind == Kind::directive || comment(part) || part.token.kind == Kind::bom)
            {
                continue;
            }
            const auto current = part.text;
            const auto prev_idx = previous_code(i);
            const auto previous = text(prev_idx);
            if (((type_word(current) || std::find(type_names.begin(), type_names.end(), current) != type_names.end())
                && (type_word(previous) || previous.empty() || one_of(previous, {"(", ",", "{", "}", ";", "=", "<"})))
                || (one_of(current, {"const", "volatile"}) && previous != ")"))
            {
                declaration = true;
            }
            if (one_of(current, {"=", ";", "{", "}", "return", ")", "?", ":"}))
            {
                declaration = false;
            }
            if (current == ")")
            {
                part.cast = cast_end(i);
            }
            if (one_of(current, {"*", "&", "&&"}) && (declaration || abstract_pointer(i) || (language == Language::cpp
                && qualified_type(i))))
            {
                part.role = Role::declarator;
                continue;
            }
            if (part.angle || part.label || previous == "operator")
            {
                continue;
            }
            if (!one_of(
                current,
                {
                    "+",
                    "-",
                    "*",
                    "&",
                    "++",
                    "--",
                    "!",
                    "~",
                    "&&",
                    "||",
                    "/",
                    "%",
                    "^",
                    "|",
                    "=",
                    "+=",
                    "-=",
                    "*=",
                    "/=",
                    "%=",
                    "&=",
                    "|=",
                    "^=",
                    "<<=",
                    ">>=",
                    "<<",
                    ">>",
                    "==",
                    "!=",
                    "<",
                    ">",
                    "<=",
                    ">=",
                    "<=>",
                    "?",
                    ":"
                }
            ))
            {
                continue;
            }
            const auto prior_role = prev_idx == missing ? Role::ordinary : parts[prev_idx].role;
            const bool expects_operand = prev_idx == missing || prior_role == Role::prefix || prior_role
                == Role::binary
                || one_of(
                    previous,
                    {"(", "[", "{", "}", ";", ",", "return", "throw", "case", "co_return", ".*", "->*", "else", "do"}
                ) || (previous == ")" && control(text(previous_code(parts[prev_idx].match))));
            if (current == "++" || current == "--")
            {
                part.role = expects_operand ? Role::prefix : Role::postfix;
            }
            else if (current == "!" || current == "~" || (expects_operand && one_of(current, {"+", "-", "*", "&"})))
            {
                part.role = Role::prefix;
            }
            else
            {
                part.role = Role::binary;
            }
        }
    }

    bool spaced(std::size_t index) const
    {
        const auto& left = parts[index - 1];
        const auto& right = parts[index];
        const auto a = left.text;
        const auto b = right.text;
        if (a == "{" && left.compact_brace)
        {
            return b != "}";
        }
        if (b == "}" && right.compact_brace)
        {
            return true;
        }
        if (right.label)
        {
            return false;
        }
        if (b == "{" && right.scope == Scope::lambda)
        {
            return true;
        }
        if (b == "::" && (left.role == Role::binary || one_of(a, {"return", "co_return", "throw", "new", "delete"})))
        {
            return true;
        }
        if (right.angle && b == "<")
        {
            return a == "template" ? settings.space_after_template_keyword : settings.space_before_template_brackets;
        }
        if (left.angle && a == "<")
        {
            return settings.space_inside_angles && !(right.angle && b == ">");
        }
        if (right.angle)
        {
            return settings.space_inside_angles && !(left.angle && one_of(a, {"<", ">", ">>"}));
        }
        if (a == "operator" && right.token.kind == Kind::punctuation)
        {
            return false;
        }
        if (a == "}" && left.scope == Scope::initializer && b == "{")
        {
            return true;
        }
        if (a == "{" && left.scope == Scope::initializer)
        {
            return settings.space_inside_braced_initializers && b != "}";
        }
        if (b == "{" && right.scope == Scope::initializer)
        {
            return one_of(a, {"=", "return", "co_return", ","});
        }
        if (b == "(" && left.angle && a != "<")
        {
            return settings.space_before_function;
        }
        if (b == "}" && right.scope == Scope::initializer)
        {
            return settings.space_inside_braced_initializers && a != "{";
        }
        if (b == "]" && a != "[" && a != "]" && text(index + 1) != "]")
        {
            return settings.space_inside_brackets;
        }
        if (a == "[" && b != "]" && b != "[" && index >= 2 && text(index - 2) != "[")
        {
            return settings.space_inside_brackets;
        }
        if (one_of(b, {",", ";", "]", ".", "->", "::", ".*", "->*"}) || one_of(a, {"[", ".", "->", "::", ".*", "->*"}))
        {
            return false;
        }
        if (a == "(" || b == ")")
        {
            return settings.space_inside_parentheses && !(a == "(" && b == ")");
        }
        if (a == ",")
        {
            return settings.space_after_comma;
        }
        if (left.role == Role::declarator && right.role == Role::declarator)
        {
            return false;
        }
        if (right.role == Role::declarator)
        {
            return (b == "*" ? settings.pointer_alignment : settings.reference_alignment) != PointerAlign::type;
        }
        if (left.role == Role::declarator)
        {
            return (a == "*" ? settings.pointer_alignment : settings.reference_alignment) != PointerAlign::name;
        }
        if (b == ":" && right.inheritance_colon)
        {
            return settings.space_before_inheritance_colon;
        }
        if (left.role == Role::binary || right.role == Role::binary)
        {
            return settings.space_binary;
        }
        if (left.cast)
        {
            return settings.space_after_cast;
        }
        if (left.role == Role::prefix)
        {
            return settings.space_after_unary_operators && !one_of(a, {"++", "--"});
        }
        if (right.role == Role::postfix)
        {
            return false;
        }
        if (b == "(")
        {
            if (control(a) || (language == Language::cpp && a == "constexpr" && index >= 2 && text(index - 2) == "if"))
            {
                return settings.space_before_control;
            }
            if (one_of(a, {"return", "throw", "co_return"}))
            {
                return true;
            }
            return settings.space_before_function;
        }
        if (b == "[")
        {
            return one_of(a, {"auto", "return", "co_return", ";"}) || (text(index + 1) == "[" && a != "[");
        }
        return true;
    }

    bool newline_before(std::size_t i) const
    {
        const auto a = text(i - 1);
        const auto b = text(i);
        const auto& left = parts[i - 1];
        const auto& right = parts[i];
        if (left.macro_wrapper || right.macro_wrapper)
        {
            return true;
        }
        if (right.unbraced)
        {
            return true;
        }
        if (a == "}" && block(left.scope) && ((b == "else" && !settings.else_own_line) || (b == "catch"
            && !settings.catch_own_line)))
        {
            return false;
        }
        if (b == "{")
        {
            switch (right.scope)
            {
                case Scope::function:
                    return settings.break_functions;
                case Scope::type:
                case Scope::enumeration:
                    return settings.break_types;
                case Scope::namespc:
                    return settings.break_namespaces;
                case Scope::lambda:
                    return settings.break_lambdas;
                case Scope::initializer:
                    return settings.break_initializers;
                default:
                    return settings.break_controls;
            }
        }
        if (left.label || left.template_head)
        {
            return true;
        }
        if ((a == "{" && left.compact_brace) || (b == "}" && right.compact_brace))
        {
            return false;
        }
        if (a == "{" && block(left.scope))
        {
            return true;
        }
        if (b == "}" && block(right.scope))
        {
            return true;
        }
        if (a == ";" && (left.parent == missing || text(left.parent) == "{"))
        {
            return true;
        }
        if (a == "}" && block(left.scope) && left.scope != Scope::lambda && left.scope != Scope::requires_body
            && !one_of(b, {";", ",", ")", "]"}) && !(b == "while" && text(left.match - 1) == "do"))
        {
            return true;
        }
        return false;
    }

    std::size_t indent_width(const Part& part) const
    {
        if (part.token.kind == Kind::directive)
        {
            switch (settings.preprocessor_indent)
            {
                case PreprocessorIndent::preserve:
                case PreprocessorIndent::none:
                case PreprocessorIndent::after_hash:
                    return 0;
                case PreprocessorIndent::before_hash:
                    return static_cast<std::size_t>(part.pp_depth) * settings.preprocessor_indent_size;
                case PreprocessorIndent::code:
                    return static_cast<std::size_t>(part.indent) * settings.indent_size;
            }
        }
        return static_cast<std::size_t>(part.indent) * settings.indent_size;
    }

    std::string format_directive(const Part& part) const
    {
        if (part.frozen || !part.in_range || settings.preprocessor_indent != PreprocessorIndent::after_hash
            || !part.text.starts_with('#'))
        {
            return std::string(part.text);
        }
        std::size_t pos = 1;
        while (pos < part.text.size() && (part.text[pos] == ' ' || part.text[pos] == '\t'))
        {
            ++pos;
        }
        if (pos == part.text.size() || part.text[pos] == '\\' || has_line(part.text.substr(pos, 1)))
        {
            return std::string(part.text);
        }
        std::string result = "#";
        result.append(static_cast<std::size_t>(part.pp_depth) * settings.preprocessor_indent_size, ' ');
        result.append(part.text.substr(pos));
        return result;
    }

    std::string normalize_directive(std::string_view raw) const
    {
        if (settings.preprocessor_indent != PreprocessorIndent::after_hash || !raw.starts_with('#'))
        {
            return std::string(raw);
        }
        std::size_t pos = 1;
        while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\t'))
        {
            ++pos;
        }
        if (pos == raw.size() || raw[pos] == '\\' || has_line(raw.substr(pos, 1)))
        {
            return std::string(raw);
        }
        std::string result = "#";
        result.append(raw.substr(pos));
        return result;
    }

    void indent(std::string& output, std::size_t columns) const
    {
        if (settings.use_tabs)
        {
            output.append(columns / settings.indent_size, '\t');
            columns %= settings.indent_size;
        }
        output.append(columns, ' ');
    }

    bool would_join(const Part& left, const Part& right) const
    {
        std::string joined(left.text);
        joined += right.text;
        const auto tokens = detail::lex(joined, language);
        // A standalone # can be read as a directive. Directives are handled before spacing.
        return tokens.size() != 2 || tokens.front().end != left.text.size() || tokens.front().kind != left.token.kind
            || tokens.back().kind != right.token.kind;
    }

    std::string_view comment_ending(std::string_view bytes) const
    {
        if (bytes.starts_with("\r\n"))
        {
            return bytes.substr(0, 2);
        }
        return bytes.substr(0, 1);
    }

    bool preserve_gap(std::size_t i) const
    {
        const auto& left = parts[i - 1];
        const auto& right = parts[i];
        if (right.frozen || left.frozen || (!left.in_range && !right.in_range))
        {
            return true;
        }
        if (!left.in_range && right.in_range && right.token.kind == Kind::directive && settings.preprocessor_indent
            == PreprocessorIndent::preserve)
        {
            return true;
        }
        if (left.in_range != right.in_range && !has_line(gap(i)) && left.token.kind != Kind::bom)
        {
            return true;
        }
        if (settings.preprocessor_indent == PreprocessorIndent::preserve)
        {
            return right.token.kind == Kind::directive || left.token.kind == Kind::directive;
        }
        return false;
    }

    static std::string_view range_enter_prefix(std::string_view bytes)
    {
        const auto pos = bytes.find_last_of("\r\n");
        return pos == bytes.npos ? bytes : bytes.substr(0, pos + 1);
    }

    static std::string_view range_exit_suffix(std::string_view bytes)
    {
        const auto pos = bytes.find_first_of("\r\n");
        return pos == bytes.npos ? bytes : bytes.substr(pos);
    }

    bool all_in_range(std::size_t first, std::size_t last) const
    {
        for (auto k = first; k <= last; ++k)
        {
            if (!parts[k].in_range)
            {
                return false;
            }
        }
        return true;
    }
    struct Boundary
    {
        unsigned lines = 0;
        bool space = false;
        bool preserve = false;
        bool comment_line = false;
    };
    bool alignment_enabled() const
    {
        return settings.align_assignments || settings.align_declarations || settings.align_trailing_comments;
    }

    unsigned line_breaks(std::string_view bytes) const
    {
        unsigned lines = 0;
        for (std::size_t j = 0; j < bytes.size(); ++j)
        {
            if (bytes[j] == '\n' || bytes[j] == '\r')
            {
                ++lines;
                if (bytes[j] == '\r' && bytes.substr(j).starts_with("\r\n"))
                {
                    ++j;
                }
            }
        }
        return lines;
    }

    unsigned alignment_blank(std::size_t i) const
    {
        if (!alignment_enabled() || settings.max_consecutive == 0)
        {
            return 0;
        }
        const unsigned lines = line_breaks(gap(i));
        return lines > 1 ? std::min(lines - 1, settings.max_consecutive) : 0;
    }

    Boundary boundary(std::size_t i) const
    {
        const auto& right = parts[i];
        if (i == 0)
        {
            return {
                0,
                false,
                !right.in_range || right.frozen || (right.token.kind == Kind::directive && settings.preprocessor_indent
                    == PreprocessorIndent::preserve)
            };
        }
        if (preserve_gap(i))
        {
            return {0, false, true};
        }
        const auto& left = parts[i - 1];
        if (left.token.kind == Kind::bom)
        {
            return {};
        }
        if (left.in_range != right.in_range)
        {
            return {has_line(gap(i)) ? 1u : 0u, false, false, false};
        }
        if (settings.preprocessor_indent != PreprocessorIndent::preserve && (right.token.kind == Kind::directive
            || left.token.kind == Kind::directive))
        {
            const unsigned count = std::max(1u, std::min(line_breaks(gap(i)), 1u + settings.max_consecutive));
            return {count, false, false, left.token.kind == Kind::line_comment};
        }
        if (left.token.kind == Kind::line_comment)
        {
            return {1 + alignment_blank(i), false, false, true};
        }
        if (comment(left) || comment(right))
        {
            return has_line(gap(i)) ? Boundary{1 + alignment_blank(i)} : Boundary{0, true};
        }
        if (newline_before(i))
        {
            unsigned extra = 0;
            if (left.definition_end == right.definition_start && left.parent == right.parent)
            {
                if (right.definition_start == Definition::function)
                {
                    extra = settings.between_functions;
                }
                if (right.definition_start == Definition::type)
                {
                    extra = settings.between_types;
                }
            }
            return {1 + std::max(alignment_blank(i), std::min(extra, settings.max_consecutive))};
        }
        return {0, spaced(i) || would_join(left, right)};
    }

    Wrap policy(ListKind kind) const
    {
        switch (kind)
        {
            case ListKind::template_parameters:
                return settings.template_parameters;
            case ListKind::template_arguments:
                return settings.template_arguments;
            case ListKind::function_parameters:
                return settings.function_parameters;
            case ListKind::call_arguments:
                return settings.call_arguments;
            case ListKind::constructor_initializers:
                return settings.constructor_initializers;
            case ListKind::base_classes:
                return settings.base_classes;
            case ListKind::braced_initializers:
                return settings.braced_initializers;
            case ListKind::enum_members:
                return settings.enum_members_one_per_line ? Wrap::always : Wrap::legacy;
        }
        return Wrap::legacy;
    }

    unsigned max_inline(ListKind kind) const
    {
        if (kind == ListKind::function_parameters)
        {
            return settings.function_parameters_max_inline;
        }
        if (kind == ListKind::call_arguments)
        {
            return settings.call_arguments_max_inline;
        }
        return 0;
    }

    bool constructor_name(std::size_t name, std::size_t parent) const
    {
        if (text(name - 1) == "::" && text(name - 2) == text(name))
        {
            return true;
        }
        if (parent == missing || parts[parent].scope != Scope::type)
        {
            return false;
        }
        for (auto j = previous_code(parent); j != missing; j = previous_code(j))
        {
            if (one_of(text(j), {";", "{", "}"}))
            {
                break;
            }
            if (one_of(text(j), {"class", "struct", "union"}))
            {
                return text(j + 1) == text(name);
            }
        }
        return false;
    }

    bool declaration_macro(std::size_t open) const
    {
        const auto name = previous_code(open);
        const auto close = parts[open].match;
        if (name == missing || close == missing || parts[name].token.kind != Kind::identifier || control(text(name))
            || type_word(text(name)))
        {
            return false;
        }
        auto next = close + 1;
        while (one_of(text(next), {"*", "&", "&&"}))
        {
            ++next;
        }
        if (next >= parts.size() || parts[next].token.kind != Kind::identifier)
        {
            return false;
        }
        return one_of(text(next + 1), {"(", ";", "[", "="});
    }

    void mark_abstract_parameters()
    {
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (text(i) != "(" || !declaration_macro(i))
            {
                continue;
            }
            for (auto j = i; j <= parts[i].match; ++j)
            {
                parts[j].frozen = true;
            }
            for (auto j = parts[i].match + 1; one_of(text(j), {"*", "&", "&&"}); ++j)
            {
                parts[j].role = Role::declarator;
            }
        }
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (text(i) != "*" || parts[i].role == Role::declarator || parts[i].frozen)
            {
                continue;
            }
            auto after = i + 1;
            while (text(after) == "*")
            {
                ++after;
            }
            if (!one_of(text(after), {",", ")"}))
            {
                continue;
            }
            const auto parent = parts[i].parent;
            if (text(parent) != "(" || parenthesis_kind(parent) != ListKind::function_parameters)
            {
                continue;
            }
            auto base = i - 1;
            while (text(base) == "*")
            {
                --base;
            }
            if (parts[base].token.kind != Kind::identifier || (base > parent + 1 && !one_of(
                text(base - 1),
                {",", "const", "volatile", "restrict"}
            )))
            {
                continue;
            }
            parts[i].role = Role::declarator;
        }
    }

    bool declaration_prefix(std::size_t name, std::size_t parent) const
    {
        if (parent != missing && text(parent) != "{")
        {
            return false;
        }
        bool has_type = false;
        for (auto j = previous_code(name); j != missing && parts[j].parent == parent; j = previous_code(j))
        {
            const auto current = text(j);
            if (one_of(current, {";", "{", "}", ":"}) || parts[j].template_head)
            {
                break;
            }
            if (current == ")" && parts[j].match != missing && declaration_macro(parts[j].match))
            {
                has_type = true;
                j = parts[j].match - 1;
                continue;
            }
            if (current == "]" && parts[j].match != missing)
            {
                j = parts[j].match;
                continue;
            }
            if (one_of(current, {"return", "co_return", "throw", "new", "delete", "case", "else", "do"}))
            {
                return false;
            }
            if (parts[j].role == Role::binary || parts[j].role == Role::prefix)
            {
                if (current == "*" && j > 0 && text(previous_code(j - 1)) == "typedef")
                {
                    return true;
                }
                return false;
            }
            if (parts[j].angle || one_of(current, {"*", "&", "&&", ",", "...", "::"}))
            {
                continue;
            }
            if (parts[j].token.kind != Kind::identifier)
            {
                return false;
            }
            if (text(j + 1) != "::")
            {
                has_type = true;
            }
        }
        return has_type;
    }

    bool parameter_leads(std::size_t open, std::size_t close) const
    {
        for (auto item = open + 1; item < close;)
        {
            auto lead = item;
            while (lead < close && comment(parts[lead]))
            {
                ++lead;
            }
            if (lead == close)
            {
                return false;
            }
            const auto first = text(lead);
            if (parts[lead].token.kind != Kind::identifier && !one_of(first, {"...", "::", "["}))
            {
                return false;
            }
            if (!type_word(first) && text(lead + 1) == "(" && !one_of(text(lead + 2), {"*", "&", "&&"}))
            {
                return false;
            }
            auto next = lead;
            for (; next < close && text(next) != ","; ++next)
            {
                if (parts[next].angle_close != missing)
                {
                    next = parts[next].angle_close;
                }
                else if (one_of(text(next), {"(", "[", "{"}) && parts[next].match != missing)
                {
                    next = parts[next].match;
                }
            }
            item = next + 1;
        }
        return true;
    }

    std::optional<ListKind> parenthesis_kind(std::size_t open) const
    {
        const auto name = previous_code(open);
        const auto close = parts[open].match;
        if (name == missing || close == missing)
        {
            return {};
        }
        const auto head = text(name);
        const auto parent = parts[open].parent;
        if (control(head)
            || one_of(
                head,
                {
                    "return",
                    "co_return",
                    "throw",
                    "sizeof",
                    "alignof",
                    "_Alignof",
                    "_Generic",
                    "decltype",
                    "requires",
                    "noexcept",
                    "typeid",
                    "static_assert",
                    "_Static_assert",
                    "operator",
                    "constexpr",
                    "if",
                    "switch",
                    "for",
                    "while"
                }
            ))
        {
            return {};
        }
        if (head == ")" && parts[name].match != missing)
        {
            const auto declarator = parts[name].match;
            if (text(declarator + 1) == "*" && declaration_prefix(declarator, parent))
            {
                return ListKind::function_parameters;
            }
            if (parts[name].cast)
            {
                return {};
            }
        }
        if (head == "]" && parts[name].match != missing)
        {
            const auto capture_prefix = text(previous_code(parts[name].match));
            if (one_of(capture_prefix, {"=", "(", "return", ",", "{", ";", ""}))
            {
                return ListKind::function_parameters;
            }
        }
        if (parts[name].token.kind == Kind::identifier)
        {
            const auto suffix = text(close + 1);
            if (constructor_name(name, parent))
            {
                return ListKind::function_parameters;
            }
            if (declaration_prefix(name, parent)
                && one_of(
                    suffix,
                    {";", "const", "volatile", "noexcept", "override", "final", "->", "requires", "&", "&&", "=", "{"}
                ))
            {
                return parameter_leads(open, close) ? std::optional(ListKind::function_parameters) : std::nullopt;
            }
            if (type_word(head))
            {
                return {};
            }
            const auto maybe_macro = std::all_of(head.begin(), head.end(), [](char c)
            {
                return (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
            });
            if (maybe_macro)
            {
                return {};
            }
            return ListKind::call_arguments;
        }
        if (one_of(head, {")", "]"}) || (parts[name].angle && one_of(head, {">", ">>"})))
        {
            return ListKind::call_arguments;
        }
        return {};
    }

    void register_list(ListKind kind, std::size_t i, std::size_t close)
    {
        // A shared closer cannot occupy two independently indented lines.
        if (i + 1 == close || text(close) == ">>")
        {
            return;
        }
        if (std::any_of(parts.begin() + i, parts.begin() + close + 1, [](const Part& part)
        {
            return part.frozen || part.token.kind == Kind::directive;
        }))
        {
            return;
        }
        List group{kind, close, {i + 1}};
        for (auto j = i + 1; j < close; ++j)
        {
            if (parts[j].angle_close != missing)
            {
                j = parts[j].angle_close;
            }
            else if (one_of(text(j), {"(", "[", "{"}) && parts[j].match != missing)
            {
                j = parts[j].match;
            }
            else if (text(j) == "," && j + 1 < close)
            {
                group.item_starts.push_back(j + 1);
            }
        }
        classified_lists[i] = std::move(group);
    }

    void mark_header_lists()
    {
        if (language != Language::cpp)
        {
            return;
        }
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            const auto scope = parts[i].scope;
            if (text(i) != "{" || (scope != Scope::function && scope != Scope::type))
            {
                continue;
            }
            const auto kind = scope == Scope::function ? ListKind::constructor_initializers : ListKind::base_classes;
            if (policy(kind) == Wrap::legacy)
            {
                continue;
            }
            for (auto j = previous_code(i); j != missing && parts[j].parent == parts[i].parent; j = previous_code(j))
            {
                const auto current = text(j);
                if (one_of(current, {";", "{"}) || parts[j].template_head)
                {
                    break;
                }
                if (current == ":" && !parts[j].label)
                {
                    auto head = previous_code(j);
                    while (one_of(text(head), {"const", "noexcept", "try"}))
                    {
                        head = previous_code(head);
                    }
                    if (kind == ListKind::base_classes || text(head) == ")")
                    {
                        register_list(kind, j, i);
                    }
                    break;
                }
                if (one_of(current, {")", "]", "}"}) && parts[j].match != missing)
                {
                    if (current == "}" && parts[j].scope != Scope::initializer)
                    {
                        break;
                    }
                    j = parts[j].match;
                }
                else if (parts[j].angle && one_of(current, {">", ">>"}))
                {
                    const auto open = angle_opener(j);
                    if (open != missing)
                    {
                        j = open;
                    }
                }
            }
        }
    }

    void classify_lists()
    {
        classified_lists.resize(parts.size());
        if (settings.template_parameters == Wrap::legacy && settings.template_arguments == Wrap::legacy
            && settings.function_parameters == Wrap::legacy && settings.call_arguments == Wrap::legacy
            && settings.constructor_initializers == Wrap::legacy && settings.base_classes == Wrap::legacy
            && settings.braced_initializers == Wrap::legacy && !settings.enum_members_one_per_line
            && settings.function_parameters_max_inline == 0 && settings.call_arguments_max_inline == 0)
        {
            return;
        }
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (text(i) == "{")
            {
                if (parts[i].scope == Scope::enumeration && settings.enum_members_one_per_line)
                {
                    register_list(ListKind::enum_members, i, parts[i].match);
                }
                else if (parts[i].scope == Scope::initializer && settings.braced_initializers != Wrap::legacy)
                {
                    register_list(ListKind::braced_initializers, i, parts[i].match);
                }
                continue;
            }
            const auto angle = parts[i].angle_close;
            const auto kind = angle != missing ? std::optional(
                text(i - 1) == "template" ? ListKind::template_parameters : ListKind::template_arguments
            ) : (text(i) == "(" ? parenthesis_kind(i) : std::nullopt);
            if (!kind || (policy(*kind) == Wrap::legacy && max_inline(*kind) == 0))
            {
                continue;
            }
            const auto close = angle != missing ? angle : parts[i].match;
            register_list(*kind, i, close);
        }
        mark_header_lists();
    }

    void mark_compact_bodies()
    {
        if (!settings.compact_empty_functions && !settings.compact_single_statement_functions
            && !settings.compact_empty_lambdas && !settings.compact_single_statement_lambdas)
        {
            return;
        }
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            auto& open = parts[i];
            if (text(i) != "{" || (open.scope != Scope::function && open.scope != Scope::lambda) || open.frozen)
            {
                continue;
            }
            const auto close = open.match;
            if (parts[close].frozen)
            {
                continue;
            }
            const bool function = open.scope == Scope::function;
            const bool empty = close == i + 1;
            const bool enabled = function ? (empty ? settings.compact_empty_functions : settings.compact_single_statement_functions) : (empty ? settings.compact_empty_lambdas : settings.compact_single_statement_lambdas);
            if (!enabled || (!empty && text(close - 1) != ";"))
            {
                continue;
            }
            auto width = indent_width(open) + (empty ? 2 : 4);
            if (function ? !settings.break_functions : !settings.break_lambdas)
            {
                for (auto j = previous_code(i); j != missing; j = previous_code(j))
                {
                    if (one_of(text(j), {";", "{", "}"}) || parts[j].template_head)
                    {
                        break;
                    }
                    width += text(j).size() + 1;
                    if (width > settings.max_line_length)
                    {
                        break;
                    }
                }
            }
            bool simple = true;
            for (auto j = i + 1; j < close; ++j)
            {
                const auto& part = parts[j];
                const auto& list = classified_lists[j];
                if (part.frozen || comment(part) || has_line(part.text) || part.token.kind == Kind::directive
                    || control(part.text) || one_of(part.text, {"else", "try", "do", "{", "}"}) || (part.text == ";"
                    && j != close - 1) || expression_policy(j) == Wrap::always || (list && (policy(list->kind)
                    == Wrap::always || (max_inline(list->kind) && list->item_starts.size() > max_inline(list->kind)))))
                {
                    simple = false;
                    break;
                }
                width += part.text.size() + (j != i + 1 && (spaced(j) || would_join(parts[j - 1], part)));
            }
            if (simple && width <= settings.max_line_length)
            {
                open.compact_brace = parts[close].compact_brace = true;
            }
        }
    }

    bool list(std::size_t i) const
    {
        if (i == 0)
        {
            return false;
        }
        if (text(i) == "{")
        {
            return parts[i].scope == Scope::initializer && text(i + 1) != "}";
        }
        if (text(i) != "(" || text(i + 1) == ")")
        {
            return false;
        }
        return (!control(text(i - 1)) && parts[i - 1].token.kind == Kind::identifier && !one_of(
            text(i - 1),
            {"return", "co_return", "throw", "sizeof", "alignof", "decltype", "requires"}
        )) || one_of(text(i - 1), {")", "]", ">", ">>"});
    }

    void mark_ternaries()
    {
        if (settings.ternary_operators == Wrap::legacy)
        {
            return;
        }
        std::vector<std::size_t> questions;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (text(i) == "?" && !parts[i].frozen)
            {
                questions.push_back(i);
            }
            if (questions.empty() || parts[questions.back()].parent != parts[i].parent)
            {
                continue;
            }
            if (text(i) == ":" && !parts[i].label && !parts[i].frozen)
            {
                parts[questions.back()].ternary_operator = true;
                parts[i].ternary_operator = true;
                questions.pop_back();
            }
            else if (one_of(text(i), {";", "}"}))
            {
                questions.pop_back();
            }
        }
    }

    Wrap expression_policy(std::size_t i) const
    {
        const auto word = text(i);
        if (parts[i].ternary_operator)
        {
            return settings.ternary_operators;
        }
        if (one_of(word, {"&&", "||"}) && parts[i].role == Role::binary)
        {
            return settings.boolean_operators;
        }
        if (settings.call_chains != Wrap::legacy && one_of(word, {".", "->"}) && i + 1 < parts.size() && parts[i
            + 1].token.kind == Kind::identifier)
        {
            auto open = i + 2;
            if (open < parts.size() && parts[open].angle_close != missing)
            {
                open = parts[open].angle_close + 1;
            }
            if (text(open) == "(")
            {
                return settings.call_chains;
            }
        }
        return Wrap::legacy;
    }

    bool expression_break(std::size_t i) const
    {
        if (expression_policy(i) != Wrap::legacy)
        {
            return true;
        }
        return parts[i].role == Role::binary
            && one_of(
                text(i),
                {"+", "-", "*", "/", "%", "&&", "||", "&", "|", "^", "==", "!=", "<", "<=", ">", ">=", "<<", ">>"}
            );
    }
    struct Flat
    {
        std::vector<Boundary> boundary;
        std::vector<std::size_t> before;
        std::vector<std::size_t> after;
        std::vector<std::size_t> line_end;
        std::vector<std::size_t> hard_end;
        std::vector<std::size_t> next_operator;
    };
    Flat flat_layout() const
    {
        Flat flat;
        const auto count = parts.size();
        flat.boundary.reserve(count);
        flat.before.resize(count);
        flat.after.resize(count);
        flat.line_end.resize(count);
        flat.hard_end.resize(count);
        flat.next_operator.resize(count);
        std::size_t width = 0;
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto target = boundary(i);
            flat.boundary.push_back(target);
            if (target.space)
            {
                ++width;
            }
            flat.before[i] = width;
            width += parts[i].token.kind == Kind::bom ? 0 : text(i).size();
            flat.after[i] = width;
        }
        auto end = count;
        auto hard_end = count;
        auto operator_index = count;
        for (std::size_t i = count; i > 0;)
        {
            --i;
            flat.line_end[i] = end;
            flat.hard_end[i] = hard_end;
            flat.next_operator[i] = operator_index;
            if (expression_break(i))
            {
                operator_index = i;
            }
            if (flat.boundary[i].lines || flat.boundary[i].preserve || has_line(text(i)) || parts[i].token.kind
                == Kind::line_comment)
            {
                hard_end = i;
            }
            if (flat.boundary[i].lines || flat.boundary[i].preserve || has_line(text(i)) || comment(parts[i]))
            {
                end = i;
                operator_index = count;
            }
        }
        return flat;
    }
    struct WrappedList
    {
        std::size_t open;
        std::size_t close;
        std::size_t base;
        std::size_t next_item = 0;
    };
    bool should_wrap(const List& group, const Flat& flat, std::size_t open, std::size_t column) const
    {
        const auto limit = max_inline(group.kind);
        if (policy(group.kind) == Wrap::always || (limit != 0 && group.item_starts.size() > limit))
        {
            return true;
        }
        const auto header_group = group.kind == ListKind::constructor_initializers || group.kind
            == ListKind::base_classes;
        auto last = header_group ? group.close - 1 : group.close;
        if (flat.hard_end[open] <= last)
        {
            return true;
        }
        const auto end = flat.hard_end[open];
        while (last + 1 < end && one_of(text(last + 1), {";", ",", ")", "}", "]", ">", ">>", "{"}))
        {
            ++last;
        }
        if (group.kind == ListKind::function_parameters)
        {
            while (last + 1 < end && one_of(
                text(last + 1),
                {"const", "volatile", "noexcept", "override", "final", "&", "&&", ";", "{"}
            ))
            {
                ++last;
            }
        }
        return column + flat.after[last] - flat.before[open] > settings.max_line_length;
    }

    static std::string_view list_setting_name(ListKind kind)
    {
        switch (kind)
        {
            case ListKind::template_parameters:
                return "wrapping.template_parameters";
            case ListKind::template_arguments:
                return "wrapping.template_arguments";
            case ListKind::function_parameters:
                return "wrapping.function_parameters";
            case ListKind::call_arguments:
                return "wrapping.call_arguments";
            case ListKind::constructor_initializers:
                return "wrapping.constructor_initializers";
            case ListKind::base_classes:
                return "wrapping.base_classes";
            case ListKind::braced_initializers:
                return "wrapping.braced_initializers";
            case ListKind::enum_members:
                return "wrapping.enum_members_one_per_line";
        }
        return "untraced";
    }

    std::pair<std::string_view, std::string_view> explain_spacing(std::size_t index) const
    {
        const auto& left = parts[index - 1];
        const auto& right = parts[index];
        const auto a = left.text;
        const auto b = right.text;
        if (b == "{" && right.scope == Scope::lambda)
        {
            return {"brace_placement", "braces.lambdas"};
        }
        if (right.angle && b == "<")
        {
            return {"spacing", a == "template" ? "spacing.after_template_keyword" : "spacing.before_template_brackets"};
        }
        if ((left.angle && a == "<") || right.angle)
        {
            return {"spacing", "spacing.inside_angles"};
        }
        if ((a == "{" && left.scope == Scope::initializer) || (b == "}" && right.scope == Scope::initializer))
        {
            return {"spacing", "spacing.inside_braced_initializers"};
        }
        if (b == "]" || a == "[")
        {
            return {"spacing", "spacing.inside_brackets"};
        }
        if (a == "(" || b == ")")
        {
            return {"spacing", "spacing.inside_parens"};
        }
        if (a == ",")
        {
            return {"spacing", "spacing.after_comma"};
        }
        if (left.role == Role::declarator || right.role == Role::declarator)
        {
            const bool is_ptr = left.role == Role::declarator ? (a == "*") : (b == "*");
            return {"declarations", is_ptr ? "declarations.pointer_alignment" : "declarations.reference_alignment"};
        }
        if (b == ":" && right.inheritance_colon)
        {
            return {"spacing", "spacing.before_inheritance_colon"};
        }
        if (left.role == Role::binary || right.role == Role::binary)
        {
            return {"spacing", "spacing.binary_operators"};
        }
        if (left.cast)
        {
            return {"spacing", "spacing.after_cast"};
        }
        if (left.role == Role::prefix)
        {
            return {"spacing", "spacing.after_unary_operators"};
        }
        if (b == "(")
        {
            return {"spacing", control(a) ? "spacing.before_control_parens" : "spacing.before_function_parens"};
        }
        return {"spacing", "spacing.tokens"};
    }

    std::string_view brace_setting(std::size_t index) const
    {
        const auto& left = parts[index - 1];
        const auto& right = parts[index];
        if (left.text == "}" && right.text == "else")
        {
            return "braces.else";
        }
        if (left.text == "}" && right.text == "catch")
        {
            return "braces.catch";
        }
        if (right.compact_brace || left.compact_brace)
        {
            return left.scope == Scope::lambda || right.scope
                == Scope::lambda ? "braces.compact_empty_lambdas" : "braces.compact_empty_functions";
        }
        switch (right.scope == Scope::none ? left.scope : right.scope)
        {
            case Scope::function:
                return "braces.functions";
            case Scope::type:
            case Scope::enumeration:
                return "braces.types";
            case Scope::namespc:
                return "braces.namespaces";
            case Scope::lambda:
                return "braces.lambdas";
            case Scope::initializer:
                return "braces.initializers";
            default:
                return "braces.controls";
        }
    }

    void explain_gap_edit(
        std::size_t i,
        bool wrapped_boundary,
        const List* wrapped_group,
        bool wrapped_close,
        bool colon_before,
        bool expr_break,
        unsigned lines,
        bool space,
        std::string_view emitted
    ) const
    {
        if (!trace || i >= parts.size())
        {
            return;
        }
        const auto orig = gap(i);
        if (emitted == orig)
        {
            return;
        }
        const auto offset = parts[i].token.begin;
        if (colon_before)
        {
            explain_at(offset, "list_wrapping", "wrapping.constructor_initializer_colon");
            return;
        }
        if (wrapped_boundary)
        {
            if (wrapped_close)
            {
                explain_at(offset, "list_wrapping", "wrapping.closing_delimiters");
            }
            else if (wrapped_group)
            {
                explain_at(offset, "list_wrapping", list_setting_name(wrapped_group->kind));
            }
            else
            {
                explain_at(offset, "list_wrapping", "general.max_line_length");
            }
            return;
        }
        if (expr_break)
        {
            const auto v = text(i);
            const auto setting = (v == "?" || v == ":") ? "wrapping.ternary_operators" : ((v == "." || v
                == "->") ? "wrapping.call_chains" : "wrapping.boolean_operators");
            explain_at(offset, "expression_wrapping", setting);
            return;
        }
        if (i > 0)
        {
            const auto a = text(i - 1);
            const auto b = text(i);
            if (b == "{" || (a == "}" && (b == "else" || b == "catch")) || parts[i].compact_brace || parts[i
                - 1].compact_brace)
            {
                explain_at(offset, "brace_placement", brace_setting(i));
                return;
            }
        }
        if (lines > 1)
        {
            explain_at(offset, "blank_lines", "general.between_functions");
            return;
        }
        const bool had_line = has_line(orig);
        if (lines == 1 && !had_line)
        {
            explain_at(offset, "line_break", "general.indent_size");
            return;
        }
        if (lines == 1 && had_line)
        {
            explain_at(offset, "indentation", "general.indent_size");
            return;
        }
        if (lines == 0 && had_line)
        {
            if (space && i > 0)
            {
                const auto [rule, setting] = explain_spacing(i);
                explain_at(offset, rule, setting);
            }
            else
            {
                explain_at(offset, "line_join", "general.max_line_length");
            }
            return;
        }
        if (i > 0)
        {
            const auto [rule, setting] = explain_spacing(i);
            explain_at(offset, rule, setting);
            return;
        }
        explain_at(offset, "untraced", "untraced");
    }

    std::string render() const
    {
        const auto eol = settings.crlf ? "\r\n"sv : "\n"sv;
        const auto flat = flat_layout();
        std::vector<WrappedList> lists;
        std::string output;
        std::size_t column = 0;
        std::size_t line_indent = 0;
        const auto update_column = [&](std::string_view bytes)
        {
            for (const char c : bytes)
            {
                if (c == '\n' || c == '\r')
                {
                    column = 0;
                }
                else if (c == '\t')
                {
                    column += settings.indent_size - column % settings.indent_size;
                }
                else
                {
                    ++column;
                }
            }
        };
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            const auto& right = parts[i];
            auto target = flat.boundary[i];
            auto width = indent_width(right);
            bool wrapped_boundary = false;
            const List* wrapped_group = nullptr;
            bool wrapped_close = false;
            bool expr_break = false;
            if (!lists.empty())
            {
                auto& active = lists.back();
                const auto& group = classified_lists[active.open];
                if (i == active.close)
                {
                    const auto attach = !settings.closing_delimiters_own_line && one_of(right.text, {")", ">", "}"})
                        && (!group || group->kind != ListKind::enum_members) && !comment(parts[i - 1]);
                    if (!attach)
                    {
                        target.lines = 1;
                    }
                    width = active.base;
                    wrapped_boundary = true;
                    wrapped_group = group ? &*group : nullptr;
                    wrapped_close = true;
                    lists.pop_back();
                }
                else if (group ? (active.next_item < group->item_starts.size() && i
                    == group->item_starts[active.next_item]) : (i == active.open + 1 || (text(i - 1) == "," && parts[i
                    - 1].parent == active.open)))
                {
                    ++active.next_item;
                    target.lines = 1;
                    width = active.base + settings.continuation;
                    wrapped_boundary = true;
                    wrapped_group = group ? &*group : nullptr;
                }
            }
            const auto& group = classified_lists[i];
            const auto saved_line_indent = line_indent;
            bool colon_before = false;
            const bool cross_boundary = i > 0 && parts[i - 1].in_range != right.in_range;
            if (!target.preserve && !cross_boundary && group && group->kind == ListKind::constructor_initializers
                && settings.constructor_initializer_colon == ColonPlacement::before && all_in_range(i, group->close) && should_wrap(
                    *group,
                    flat,
                    i,
                    column
                ))
            {
                target.lines = 1;
                target.space = false;
                width = line_indent + settings.continuation;
                colon_before = true;
            }
            const auto gap_start = output.size();
            if (target.preserve)
            {
                const auto original = gap(i);
                output += original;
                update_column(original);
                if (has_line(original) || i == 0)
                {
                    line_indent = column;
                }
            }
            else if (cross_boundary)
            {
                const auto original = gap(i);
                if (right.in_range)
                {
                    const auto prefix = range_enter_prefix(original);
                    output += prefix;
                    indent(output, width);
                    column = line_indent = width;
                }
                else
                {
                    const auto suffix = range_exit_suffix(original);
                    output += suffix;
                    update_column(suffix);
                    line_indent = column;
                }
            }
            else if (!target.lines && right.token.kind == Kind::directive && (i == 0 || (i == 1 && parts[0].token.kind
                == Kind::bom)))
            {
                indent(output, width);
                column = line_indent = width;
            }
            else
            {
                if (!target.lines && !wrapped_boundary && expression_break(i) && i != 0 && flat.line_end[i] > i
                    && !comment(parts[i - 1]))
                {
                    const auto end = flat.line_end[i];
                    const auto next = std::min(end, flat.next_operator[i]);
                    const auto remaining = flat.after[end - 1] - flat.before[i];
                    const auto chunk = flat.after[next - 1] - flat.before[i];
                    const auto force = expression_policy(i) == Wrap::always;
                    if (force || (column + target.space + remaining > settings.max_line_length && (column
                        + target.space + chunk >= settings.max_line_length || next == end)))
                    {
                        target.lines = 1;
                        expr_break = true;
                        const auto statement = indent_width(right);
                        width = std::max(
                            statement,
                            lists.empty() ? statement : lists.back().base + settings.continuation
                        ) + settings.continuation;
                    }
                }
                if (target.lines)
                {
                    if (target.comment_line)
                    {
                        output += comment_ending(gap(i));
                    }
                    for (auto count = target.lines - target.comment_line; count > 0; --count)
                    {
                        output += eol;
                    }
                    indent(output, width);
                    column = line_indent = width;
                }
                else if (target.space)
                {
                    output += ' ';
                    ++column;
                }
            }
            if (trace && !target.preserve)
            {
                explain_gap_edit(
                    i,
                    wrapped_boundary,
                    wrapped_group,
                    wrapped_close,
                    colon_before,
                    expr_break,
                    target.lines,
                    target.space,
                    std::string_view(output).substr(gap_start)
                );
            }
            if (!target.preserve && group && all_in_range(i, group->close))
            {
                if (colon_before)
                {
                    lists.push_back({i, group->close, saved_line_indent, 1});
                }
                else if (should_wrap(*group, flat, i, column))
                {
                    lists.push_back({i, group->close, line_indent});
                }
            }
            else if (!target.preserve && list(i))
            {
                const auto close = right.match;
                if (close != missing && all_in_range(i, close) && flat.line_end[i] > close)
                {
                    auto last = close;
                    if (flat.line_end[i] > close + 1 && one_of(text(close + 1), {";", "{"}))
                    {
                        ++last;
                    }
                    if (column + flat.after[last] - flat.before[i] > settings.max_line_length)
                    {
                        lists.push_back({i, close, line_indent});
                    }
                }
            }
            if (right.token.kind == Kind::directive)
            {
                const auto text_out = format_directive(right);
                if (trace && text_out != right.text)
                {
                    explain_at(right.token.begin, "preprocessor_indent", "preprocessor.indent");
                }
                output += text_out;
                update_column(text_out);
            }
            else
            {
                output += right.text;
                if (right.token.kind != Kind::bom)
                {
                    update_column(right.text);
                }
            }
        }
        if (!parts.empty() && (!parts.back().in_range || parts.back().frozen || parts.back().token.kind
            == Kind::directive || parts.back().token.kind == Kind::line_comment))
        {
            output += gap(parts.size());
        }
        else if (settings.final_newline)
        {
            if (trace && gap(parts.size()) != eol)
            {
                explain_at(parts.empty() ? 0 : parts.back().token.end, "final_newline", "general.final_newline");
            }
            output += eol;
        }
        return output;
    }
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
    std::size_t alignment_token(const PhysicalLine& line, Alignment alignment) const
    {
        if (line.opaque || line.first == missing || line.first == line.last)
        {
            return missing;
        }
        auto end = line.last;
        if (alignment == Alignment::trailing_comment)
        {
            if (parts[end].token.kind != Kind::line_comment)
            {
                return missing;
            }
            for (auto i = line.first; i < end; ++i)
            {
                if (one_of(text(i), {"{", "}"}) && block(parts[i].scope))
                {
                    return missing;
                }
            }
            return end;
        }
        if (parts[end].token.kind == Kind::line_comment)
        {
            --end;
        }
        const auto parent = parts[line.first].parent;
        if (text(end) != ";" || (parent != missing && text(parent) != "{"))
        {
            return missing;
        }
        auto equals = missing;
        for (auto i = line.first; i < end; ++i)
        {
            if (parts[i].parent != parent)
            {
                continue;
            }
            if (text(i) == "=")
            {
                if (equals != missing)
                {
                    return missing;
                }
                equals = i;
            }
            if (one_of(text(i), {",", "{", "}", ";"}) || comment(parts[i]))
            {
                return missing;
            }
        }
        if (alignment == Alignment::assignment)
        {
            return equals;
        }
        const auto first = text(line.first);
        if (!type_word(first) && std::find(type_names.begin(), type_names.end(), first) == type_names.end())
        {
            return missing;
        }
        const auto name = (equals == missing ? end : equals) - 1;
        if (name <= line.first || parts[name].token.kind != Kind::identifier)
        {
            return missing;
        }
        auto target = name;
        for (auto i = line.first; i < name; ++i)
        {
            if (parts[i].token.kind == Kind::identifier || parts[i].angle || text(i) == "::")
            {
                continue;
            }
            if (parts[i].role != Role::declarator)
            {
                return missing;
            }
            const auto type_aligned = (text(i) == "*" ? settings.pointer_alignment : settings.reference_alignment)
                == PointerAlign::type;
            if (!type_aligned)
            {
                target = std::min(target, i);
            }
        }
        return target;
    }

    void align(std::string& output, Alignment alignment) const
    {
        std::vector<Token> tokens;
        for (const auto& token : detail::lex(output, language))
        {
            if (token.kind != Kind::whitespace)
            {
                tokens.push_back(token);
            }
        }
        if (tokens.size() != parts.size())
        {
            return;
        }
        const auto starts = line_starts(output);
        std::vector<PhysicalLine> lines(starts.size());
        for (std::size_t i = 0; i < tokens.size(); ++i)
        {
            const auto first = line_at(starts, tokens[i].begin);
            const auto last = line_at(starts, tokens[i].end - 1);
            const bool opaque = first != last || parts[i].frozen || !parts[i].in_range || parts[i].token.kind
                == Kind::directive || parts[i].token.kind == Kind::bom;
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
        struct Candidate
        {
            std::size_t offset;
            std::size_t column;
            std::size_t width;
            std::size_t part_index;
        };
        std::vector<Candidate> group;
        std::vector<std::pair<std::size_t, std::size_t>> edits;
        std::size_t previous_parent = missing;
        std::size_t previous_indent = 0;
        const auto align_setting = alignment == Alignment::assignment ? "alignment.assignments"sv : (alignment
            == Alignment::declaration ? "alignment.declarations"sv : "alignment.trailing_comments"sv);
        const auto flush = [&]()
        {
            std::size_t target = 0;
            for (const auto& candidate : group)
            {
                target = std::max(target, candidate.column);
            }
            if (std::ranges::all_of(group, [&](const Candidate& candidate)
            {
                return candidate.width + target - candidate.column <= settings.max_line_length;
            }))
            {
                for (const auto& candidate : group)
                {
                    if (target > candidate.column)
                    {
                        edits.emplace_back(candidate.offset, target - candidate.column);
                        explain_at(parts[candidate.part_index].token.begin, "alignment", align_setting);
                    }
                }
            }
            group.clear();
        };
        for (std::size_t row = 0; row < lines.size(); ++row)
        {
            const auto& line = lines[row];
            const auto candidate = alignment_token(line, alignment);
            if (candidate == missing || candidate == 0 || preserve_gap(candidate))
            {
                flush();
                continue;
            }
            const auto parent = parts[line.first].parent;
            const auto bytes = std::string_view(output).substr(starts[row]);
            const auto indent = columns(bytes.substr(0, tokens[line.first].begin - starts[row]), settings.indent_size);
            if (parent != previous_parent || indent != previous_indent)
            {
                flush();
            }
            const auto offset = tokens[candidate].begin;
            const auto column = columns(bytes.substr(0, offset - starts[row]), settings.indent_size);
            const auto width = columns(bytes.substr(0, tokens[line.last].end - starts[row]), settings.indent_size);
            group.push_back({offset, column, width, candidate});
            previous_parent = parent;
            previous_indent = indent;
        }
        flush();
        for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit)
        {
            output.insert(edit->first, edit->second, ' ');
        }
    }

    void align_output(std::string& output) const
    {
        if (settings.align_declarations)
        {
            align(output, Alignment::declaration);
        }
        if (settings.align_assignments)
        {
            align(output, Alignment::assignment);
        }
        if (settings.align_trailing_comments)
        {
            align(output, Alignment::trailing_comment);
        }
    }

    void reflow_comment_output(std::string& output) const
    {
        if (!settings.reflow_comments)
        {
            return;
        }
        std::vector<std::optional<std::size_t>> source_offsets(parts.size());
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (parts[i].in_range)
            {
                source_offsets[i] = parts[i].token.begin;
            }
        }
        const auto edits = detail::comment_reflow_edits(output, language, settings, source_offsets);
        const auto setting = settings.join_comment_paragraphs ? "comments.join_paragraphs" : "comments.reflow";
        for (const auto& edit : edits)
        {
            if (edit.source_offset)
            {
                explain_at(*edit.source_offset, "comment_reflow", setting);
            }
        }
        for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit)
        {
            output.replace(edit->begin, edit->end - edit->begin, edit->replacement);
        }
    }

    bool directive_matches(std::size_t part_idx, std::string_view out_text) const
    {
        if (parts[part_idx].token.kind != Kind::directive || parts[part_idx].frozen || !parts[part_idx].in_range
            || settings.preprocessor_indent != PreprocessorIndent::after_hash)
        {
            return out_text == text(part_idx);
        }
        return normalize_directive(out_text) == normalize_directive(text(part_idx));
    }

    bool gap_matches(std::size_t part_idx, std::string_view new_gap) const
    {
        if (preserve_gap(part_idx))
        {
            return new_gap == gap(part_idx);
        }
        const auto& left = parts[part_idx - 1];
        const auto& right = parts[part_idx];
        if (left.in_range != right.in_range)
        {
            const auto orig = gap(part_idx);
            if (!has_line(orig))
            {
                return left.token.kind == Kind::bom || new_gap == orig;
            }
            if (right.in_range)
            {
                const auto prefix = range_enter_prefix(orig);
                if (!new_gap.starts_with(prefix))
                {
                    return false;
                }
                for (const char c : new_gap.substr(prefix.size()))
                {
                    if (!is_horiz(c))
                    {
                        return false;
                    }
                }
                return true;
            }
            return new_gap == range_exit_suffix(orig);
        }
        if (left.token.kind == Kind::line_comment && comment_ending(new_gap) != comment_ending(gap(part_idx)))
        {
            return false;
        }
        if (settings.preprocessor_indent != PreprocessorIndent::preserve && (right.token.kind == Kind::directive
            || left.token.kind == Kind::directive))
        {
            for (const char c : new_gap)
            {
                if (!is_space_or_eol(c))
                {
                    return false;
                }
            }
            const auto old_lines = line_breaks(gap(part_idx));
            const auto new_lines = line_breaks(new_gap);
            if (old_lines >= 1 && (new_lines == 0 || new_lines > old_lines))
            {
                return false;
            }
        }
        return true;
    }

    static bool parse_include_directive(std::string_view raw, Language language, std::string& header, bool& angled)
    {
        if (raw.find("\\\n") != raw.npos || raw.find("\\\r") != raw.npos)
        {
            return false;
        }
        const auto body = directive_body(raw);
        const auto words = directive_words(body, language);
        if (words.empty() || words.front() != "include")
        {
            return false;
        }
        const auto kw = body.find("include");
        if (kw == body.npos)
        {
            return false;
        }
        std::size_t pos = kw + 7;
        while (pos < body.size() && is_horiz(body[pos]))
        {
            ++pos;
        }
        if (pos >= body.size())
        {
            return false;
        }
        if (body[pos] == '"')
        {
            const auto close = body.find('"', pos + 1);
            if (close == body.npos)
            {
                return false;
            }
            angled = false;
            header = body.substr(pos + 1, close - pos - 1);
            return true;
        }
        if (body[pos] == '<')
        {
            const auto close = body.find('>', pos + 1);
            if (close == body.npos)
            {
                return false;
            }
            angled = true;
            header = body.substr(pos + 1, close - pos - 1);
            return true;
        }
        return false;
    }

    static std::string ascii_lower(std::string_view text)
    {
        std::string out(text);
        for (char& c : out)
        {
            if (c >= 'A' && c <= 'Z')
            {
                c += 'a' - 'A';
            }
        }
        return out;
    }

    void sort_includes_output(std::string& output) const
    {
        if (settings.sort_includes == IncludeSort::preserve)
        {
            return;
        }
        std::vector<Token> tokens;
        for (const auto& token : detail::lex(output, language))
        {
            if (token.kind != Kind::whitespace)
            {
                tokens.push_back(token);
            }
        }
        const auto starts = line_starts(output);
        const std::string_view bytes(output);
        const bool indexed = tokens.size() == parts.size();
        struct Edit
        {
            std::size_t begin;
            std::size_t end;
            std::string replacement;
        };
        std::vector<Edit> edits;
        for (std::size_t i = 0; i < tokens.size();)
        {
            std::string header;
            bool angled = false;
            if (tokens[i].kind != Kind::directive || (indexed && (parts[i].frozen || !parts[i].in_range))
                || !parse_include_directive(tokens[i].spelling(bytes), language, header, angled))
            {
                ++i;
                continue;
            }
            struct Item
            {
                std::size_t group;
                std::string lower;
                std::string raw_header;
                std::string_view line_slice;
                std::string_view sep;
            };
            std::vector<Item> items;
            auto add_item = [&](std::size_t idx, std::string hdr, bool ang)
            {
                const auto row = line_at(starts, tokens[idx].begin);
                const auto line_end = tokens[idx].end;
                std::string_view sep;
                if (row + 1 < starts.size())
                {
                    sep = bytes.substr(line_end, starts[row + 1] - line_end);
                }
                items.push_back(
                    {
                        settings.group_includes_angled ? (ang ? 1u : 0u) : 0u,
                        ascii_lower(hdr),
                        std::move(hdr),
                        bytes.substr(starts[row], line_end - starts[row]),
                        sep
                    }
                );
            };
            add_item(i, std::move(header), angled);
            auto j = i + 1;
            auto prev_row = line_at(starts, tokens[i].begin);
            while (j < tokens.size() && tokens[j].kind == Kind::directive && (!indexed || (!parts[j].frozen
                && parts[j].in_range)))
            {
                const auto next_row = line_at(starts, tokens[j].begin);
                if (next_row != prev_row + 1)
                {
                    break;
                }
                std::string next_hdr;
                bool next_ang = false;
                if (!parse_include_directive(tokens[j].spelling(bytes), language, next_hdr, next_ang))
                {
                    break;
                }
                add_item(j, std::move(next_hdr), next_ang);
                prev_row = next_row;
                ++j;
            }
            if (items.size() > 1)
            {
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
                    if (order[k] != k)
                    {
                        changed = true;
                    }
                }
                if (changed)
                {
                    const auto span_begin = starts[line_at(starts, tokens[i].begin)];
                    const auto span_end = tokens[j - 1].end;
                    std::string rebuilt;
                    for (std::size_t k = 0; k < order.size(); ++k)
                    {
                        rebuilt.append(items[order[k]].line_slice);
                        if (k + 1 < order.size())
                        {
                            rebuilt.append(items[k].sep);
                        }
                    }
                    if (rebuilt != bytes.substr(span_begin, span_end - span_begin))
                    {
                        if (indexed)
                        {
                            explain_at(parts[i].token.begin, "include_sorting", "includes.sort");
                        }
                        edits.push_back({span_begin, span_end, std::move(rebuilt)});
                    }
                }
            }
            i = j;
        }
        for (auto edit = edits.rbegin(); edit != edits.rend(); ++edit)
        {
            output.replace(edit->begin, edit->end - edit->begin, edit->replacement);
        }
    }

    bool match_include_run(const std::vector<Token>& updated, std::string_view output, std::size_t& i, std::size_t& j) const
    {
        if (settings.sort_includes == IncludeSort::preserve)
        {
            return false;
        }
        std::string hdr;
        bool ang = false;
        auto can_include_orig = [&](std::size_t idx)
        {
            return idx < parts.size() && parts[idx].token.kind == Kind::directive && !parts[idx].frozen
                && parts[idx].in_range && parse_include_directive(text(idx), language, hdr, ang);
        };
        auto can_include_out = [&](std::size_t idx)
        {
            return idx < updated.size() && updated[idx].kind == Kind::directive
                && parse_include_directive(updated[idx].spelling(output), language, hdr, ang);
        };
        if (!can_include_orig(i) || !can_include_out(j))
        {
            return false;
        }
        auto i_end = i + 1;
        while (can_include_orig(i_end) && line_breaks(gap(i_end)) == 1)
        {
            ++i_end;
        }
        auto j_end = j + 1;
        while (can_include_out(j_end))
        {
            const auto new_gap = output.substr(updated[j_end - 1].end, updated[j_end].begin - updated[j_end - 1].end);
            if (line_breaks(new_gap) != 1)
            {
                break;
            }
            ++j_end;
        }
        if (i_end - i != j_end - j)
        {
            return false;
        }
        std::vector<std::string> orig_norm;
        std::vector<std::string> out_norm;
        for (auto k = i; k < i_end; ++k)
        {
            orig_norm.push_back(normalize_directive(text(k)));
        }
        for (auto k = j; k < j_end; ++k)
        {
            if (k > j)
            {
                const auto new_gap = output.substr(updated[k - 1].end, updated[k].begin - updated[k - 1].end);
                for (const char c : new_gap)
                {
                    if (!is_space_or_eol(c))
                    {
                        return false;
                    }
                }
            }
            out_norm.push_back(normalize_directive(updated[k].spelling(output)));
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

    bool validates(std::string_view output) const
    {
        std::vector<Token> updated;
        for (const auto& token : detail::lex(output, language))
        {
            if (token.kind != Kind::whitespace)
            {
                updated.push_back(token);
            }
        }
        if (!settings.reflow_comments)
        {
            std::size_t i = 0;
            std::size_t j = 0;
            while (i < parts.size() && j < updated.size())
            {
                if (i > 0 && j > 0)
                {
                    const auto new_gap = output.substr(updated[j - 1].end, updated[j].begin - updated[j - 1].end);
                    if (!gap_matches(i, new_gap))
                    {
                        return false;
                    }
                }
                const auto old_i = i;
                const auto old_j = j;
                if (match_include_run(updated, output, i, j))
                {
                    (void) old_i;
                    (void) old_j;
                    continue;
                }
                if (updated[j].kind != parts[i].token.kind || !directive_matches(i, updated[j].spelling(output)))
                {
                    return false;
                }
                ++i;
                ++j;
            }
            return i == parts.size() && j == updated.size();
        }
        std::size_t i = 0;
        std::size_t j = 0;
        std::size_t prev_anchor_i = missing;
        std::size_t prev_anchor_j = missing;
        bool in_frozen_out = false;
        const auto is_orig_anchor = [&](std::size_t idx)
        {
            return !comment(parts[idx]) || parts[idx].frozen;
        };
        const auto is_out_marker = [&](std::size_t idx)
        {
            if (!detail::is_cstyle_marker(updated[idx], output))
            {
                return false;
            }
            auto pos = updated[idx].begin;
            while (pos > 0 && is_horiz(output[pos - 1]))
            {
                --pos;
            }
            return pos == 0 || has_line(output.substr(pos - 1, 1));
        };
        const auto is_out_anchor = [&](std::size_t idx)
        {
            const auto kind = updated[idx].kind;
            if (kind != Kind::line_comment && kind != Kind::block_comment)
            {
                return true;
            }
            if (is_out_marker(idx))
            {
                return true;
            }
            return in_frozen_out;
        };
        while (true)
        {
            std::vector<std::string_view> orig_words;
            std::vector<std::string_view> new_words;
            while (i < parts.size() && !is_orig_anchor(i))
            {
                detail::append_comment_words(text(i), parts[i].token.kind, orig_words);
                ++i;
            }
            while (j < updated.size() && !is_out_anchor(j))
            {
                detail::append_comment_words(updated[j].spelling(output), updated[j].kind, new_words);
                ++j;
            }
            if (orig_words != new_words)
            {
                return false;
            }
            if (i == parts.size() || j == updated.size())
            {
                return i == parts.size() && j == updated.size();
            }
            if (prev_anchor_i == i - 1 && prev_anchor_j == j - 1 && i > 0)
            {
                const auto new_gap = output.substr(updated[j - 1].end, updated[j].begin - updated[j - 1].end);
                if (!gap_matches(i, new_gap))
                {
                    return false;
                }
            }
            else if (i > 0 && j > 0 && parts[i - 1].token.kind == Kind::line_comment && updated[j - 1].kind
                == Kind::line_comment)
            {
                const auto new_gap = output.substr(updated[j - 1].end, updated[j].begin - updated[j - 1].end);
                if (comment_ending(new_gap) != comment_ending(gap(i)))
                {
                    return false;
                }
            }
            const auto old_i = i;
            const auto old_j = j;
            if (match_include_run(updated, output, i, j))
            {
                (void) old_i;
                prev_anchor_i = i - 1;
                prev_anchor_j = j - 1;
                continue;
            }
            const auto out_text = updated[j].spelling(output);
            if (updated[j].kind != parts[i].token.kind || !directive_matches(i, out_text))
            {
                return false;
            }
            if (is_out_marker(j))
            {
                in_frozen_out = out_text.find("off") != out_text.npos;
            }
            prev_anchor_i = i++;
            prev_anchor_j = j++;
        }
    }

    bool span_safe(std::size_t first, std::size_t last) const
    {
        for (auto k = first; k <= last; ++k)
        {
            if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper || parts[k].token.kind
                == Kind::directive)
            {
                return false;
            }
        }
        return true;
    }

    std::size_t find_statement_end(std::size_t pos, std::size_t expected_parent, unsigned depth = 0) const
    {
        if (depth > 128 || pos >= parts.size())
        {
            return missing;
        }
        while (pos < parts.size() && text(pos) == "[" && pos + 1 < parts.size() && text(pos + 1) == "["
            && parts[pos].match != missing)
        {
            const auto close = parts[pos].match;
            if (!span_safe(pos, close))
            {
                return missing;
            }
            const auto next = next_code(close);
            if (next == missing || !span_safe(close, next))
            {
                return missing;
            }
            pos = next;
        }
        while (pos < parts.size() && parts[pos].token.kind == Kind::identifier
            && !one_of(text(pos), {"case", "default"}))
        {
            const auto colon = next_code(pos);
            if (colon == missing || text(colon) != ":" || parts[colon].parent != expected_parent)
            {
                break;
            }
            if (!span_safe(pos, colon))
            {
                return missing;
            }
            const auto next = next_code(colon);
            if (next == missing || !span_safe(colon, next))
            {
                return missing;
            }
            pos = next;
        }
        if (!span_safe(pos, pos))
        {
            return missing;
        }
        if (text(pos) == ";")
        {
            return pos;
        }
        if (text(pos) == "{")
        {
            const auto close = parts[pos].match;
            if (close == missing || parts[pos].parent != expected_parent)
            {
                return missing;
            }
            for (auto k = pos; k <= close; ++k)
            {
                if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper)
                {
                    return missing;
                }
            }
            return close;
        }
        if (text(pos) == "if")
        {
            auto next = next_code(pos);
            if (next != missing && language == Language::cpp && text(next) == "constexpr")
            {
                next = next_code(next);
            }
            if (next == missing || text(next) != "(" || parts[next].match == missing)
            {
                return missing;
            }
            const auto then_start = next_code(parts[next].match);
            if (then_start == missing || !span_safe(pos, then_start))
            {
                return missing;
            }
            const auto then_end = find_statement_end(then_start, expected_parent, depth + 1);
            if (then_end == missing)
            {
                return missing;
            }
            const auto after_then = next_code(then_end);
            if (after_then != missing && text(after_then) == "else" && parts[after_then].parent == expected_parent)
            {
                const auto else_start = next_code(after_then);
                if (else_start == missing || !span_safe(then_end + 1, else_start))
                {
                    return missing;
                }
                return find_statement_end(else_start, expected_parent, depth + 1);
            }
            return then_end;
        }
        if (one_of(text(pos), {"for", "while", "switch"}))
        {
            const auto open = next_code(pos);
            if (open == missing || text(open) != "(" || parts[open].match == missing)
            {
                return missing;
            }
            const auto body_start = next_code(parts[open].match);
            if (body_start == missing || !span_safe(pos, body_start))
            {
                return missing;
            }
            return find_statement_end(body_start, expected_parent, depth + 1);
        }
        if (text(pos) == "do")
        {
            const auto body_start = next_code(pos);
            if (body_start == missing || !span_safe(pos, body_start))
            {
                return missing;
            }
            const auto body_end = find_statement_end(body_start, expected_parent, depth + 1);
            if (body_end == missing)
            {
                return missing;
            }
            const auto kw = next_code(body_end);
            if (kw == missing || text(kw) != "while")
            {
                return missing;
            }
            const auto open = next_code(kw);
            if (open == missing || text(open) != "(" || parts[open].match == missing)
            {
                return missing;
            }
            const auto semi = next_code(parts[open].match);
            if (semi == missing || text(semi) != ";" || !span_safe(body_end + 1, semi))
            {
                return missing;
            }
            return semi;
        }
        if (text(pos) == "try")
        {
            const auto open = next_code(pos);
            if (open == missing || text(open) != "{" || parts[open].match == missing || !span_safe(pos, open))
            {
                return missing;
            }
            auto end = parts[open].match;
            for (auto k = open; k <= end; ++k)
            {
                if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper)
                {
                    return missing;
                }
            }
            while (true)
            {
                const auto c_kw = next_code(end);
                if (c_kw == missing || text(c_kw) != "catch" || parts[c_kw].parent != expected_parent)
                {
                    break;
                }
                const auto c_open = next_code(c_kw);
                if (c_open == missing || text(c_open) != "(" || parts[c_open].match == missing)
                {
                    return missing;
                }
                const auto b_open = next_code(parts[c_open].match);
                if (b_open == missing || text(b_open) != "{" || parts[b_open].match == missing || !span_safe(
                    end + 1,
                    b_open
                ))
                {
                    return missing;
                }
                end = parts[b_open].match;
                for (auto k = b_open; k <= end; ++k)
                {
                    if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper)
                    {
                        return missing;
                    }
                }
            }
            return end;
        }
        for (auto j = pos; j < parts.size(); ++j)
        {
            if (parts[j].excluded || parts[j].linkage_token || parts[j].macro_wrapper || parts[j].token.kind
                == Kind::directive)
            {
                return missing;
            }
            if (one_of(text(j), {"(", "[", "{"}) && parts[j].match != missing)
            {
                const auto close = parts[j].match;
                for (auto k = j; k <= close; ++k)
                {
                    if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper)
                    {
                        return missing;
                    }
                }
                j = close;
                continue;
            }
            if (parts[j].parent == expected_parent)
            {
                if (text(j) == ";")
                {
                    return j;
                }
                if (text(j) == "}" || text(j) == "else")
                {
                    return missing;
                }
            }
        }
        return missing;
    }
    struct BraceInsertionPlan
    {
        std::string rewritten;
        std::vector<bool> in_range;
        std::vector<std::pair<std::size_t, std::size_t>> explain_insertions;
        std::vector<bool> inserted_is_open;
    };
    bool prepare_brace_insertions(BraceInsertionPlan& plan) const
    {
        struct Insertion
        {
            std::size_t after_part;
            std::size_t offset;
            bool open;
            std::string bytes;
        };
        std::vector<bool> do_while_tail(parts.size(), false);
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            if (text(i) != "do" || !span_safe(i, i))
            {
                continue;
            }
            const auto first_body = next_code(i);
            if (first_body == missing || !span_safe(i, first_body))
            {
                continue;
            }
            const auto body_end = find_statement_end(first_body, parts[i].parent);
            if (body_end == missing)
            {
                continue;
            }
            const auto kw = next_code(body_end);
            if (kw != missing && text(kw) == "while")
            {
                do_while_tail[kw] = true;
            }
        }
        const auto starts = line_starts(source);
        const auto eol = settings.crlf ? "\r\n"sv : "\n"sv;
        std::vector<Insertion> insertions;
        for (std::size_t i = 0; i < parts.size(); ++i)
        {
            std::size_t stmt_kw = missing;
            if (text(i) == ")")
            {
                const auto kw = control_head(i);
                if (kw == missing || !one_of(text(kw), {"if", "for", "while", "switch"}) || do_while_tail[kw])
                {
                    continue;
                }
                stmt_kw = kw;
            }
            else if (one_of(text(i), {"else", "do"}))
            {
                stmt_kw = i;
            }
            else
            {
                continue;
            }
            const auto first_body = next_code(i);
            if (first_body == missing || text(first_body) == "{")
            {
                continue;
            }
            if (text(i) == "else" && text(first_body) == "if")
            {
                continue;
            }
            if (!span_safe(stmt_kw, first_body))
            {
                continue;
            }
            const auto body_end = find_statement_end(first_body, parts[stmt_kw].parent);
            if (body_end == missing)
            {
                continue;
            }
            bool eligible = !parts[stmt_kw].frozen && !parts[i].frozen && !parts[body_end].frozen;
            for (auto k = stmt_kw; eligible && k <= body_end; ++k)
            {
                if (parts[k].excluded || !parts[k].in_range || parts[k].linkage_token || parts[k].macro_wrapper)
                {
                    eligible = false;
                }
            }
            if (!eligible)
            {
                continue;
            }
            auto open_anchor = i;
            const auto h_line = line_at(starts, parts[i].token.end - 1);
            while (open_anchor + 1 < first_body && comment(parts[open_anchor + 1])
                   && line_at(starts, parts[open_anchor + 1].token.begin) == h_line)
            {
                ++open_anchor;
            }
            std::string open_bytes;
            if (parts[open_anchor].token.kind == Kind::line_comment)
            {
                const auto ending = comment_ending(gap(open_anchor + 1));
                open_bytes = std::string(ending.empty() ? eol : ending) + "{ ";
            }
            else if (settings.break_controls && !has_line(gap(open_anchor + 1)))
            {
                open_bytes = std::string(eol) + "{ ";
            }
            else
            {
                open_bytes = " { ";
            }
            auto close_anchor = body_end;
            const auto b_line = line_at(starts, parts[body_end].token.end - 1);
            auto scan = body_end + 1;
            bool code_on_same_line = false;
            while (scan < parts.size() && line_at(starts, parts[scan].token.begin) == b_line)
            {
                if (!comment(parts[scan]))
                {
                    code_on_same_line = true;
                    break;
                }
                ++scan;
            }
            if (!code_on_same_line)
            {
                while (close_anchor + 1 < parts.size() && comment(parts[close_anchor + 1])
                       && line_at(starts, parts[close_anchor + 1].token.begin) == b_line)
                {
                    ++close_anchor;
                }
            }
            std::string close_bytes;
            const bool has_following = close_anchor + 1 < parts.size();
            if (parts[close_anchor].token.kind == Kind::line_comment)
            {
                const auto ending = has_following ? comment_ending(gap(close_anchor + 1)) : ""sv;
                close_bytes = std::string(ending.empty() ? eol : ending) + (has_following ? "} " : "}");
            }
            else
            {
                close_bytes = has_following ? " } " : " }";
            }
            insertions.push_back({open_anchor, parts[open_anchor].token.end, true, std::move(open_bytes)});
            insertions.push_back({close_anchor, parts[close_anchor].token.end, false, std::move(close_bytes)});
        }
        if (insertions.empty())
        {
            return false;
        }
        std::stable_sort(insertions.begin(), insertions.end(), [](const Insertion& a, const Insertion& b)
        {
            if (a.after_part != b.after_part)
            {
                return a.after_part < b.after_part;
            }
            return a.offset < b.offset;
        });
        plan.rewritten.reserve(source.size() + insertions.size() * 4);
        std::size_t cursor = 0;
        std::size_t ins_idx = 0;
        for (std::size_t p = 0; p < parts.size(); ++p)
        {
            plan.in_range.push_back(parts[p].in_range);
            plan.inserted_is_open.push_back(false);
            while (ins_idx < insertions.size() && insertions[ins_idx].after_part == p)
            {
                const auto& ins = insertions[ins_idx];
                plan.rewritten.append(source.substr(cursor, ins.offset - cursor));
                plan.rewritten.append(ins.bytes);
                cursor = ins.offset;
                plan.explain_insertions.push_back({ins.offset, ins.bytes.size()});
                plan.in_range.push_back(true);
                plan.inserted_is_open.push_back(true);
                explain_at(ins.offset, "brace_insertion", "braces.insert_control_braces");
                ++ins_idx;
            }
        }
        plan.rewritten.append(source.substr(cursor));
        return true;
    }

    bool apply_ranges(
        const std::vector<LineRange>& line_ranges,
        const std::vector<ByteRange>& byte_ranges,
        std::string& message
    )
    {
        if (line_ranges.empty() && byte_ranges.empty())
        {
            return true;
        }
        const auto starts = line_starts(source);
        std::vector<LineRange> active;
        for (const auto& range : line_ranges)
        {
            if (range.start == 0 || range.end < range.start)
            {
                message = "invalid line range";
                return false;
            }
            active.push_back(range);
        }
        for (const auto& range : byte_ranges)
        {
            if (range.offset > source.size() || range.length > source.size() - range.offset)
            {
                message = "invalid byte range";
                return false;
            }
            const auto begin_line = range.offset == source.size() ? starts.size() : line_at(starts, range.offset) + 1;
            const auto end_off = range.length == 0 ? range.offset : range.offset + range.length - 1;
            const auto end_line = end_off == source.size() ? starts.size() : line_at(starts, end_off) + 1;
            active.push_back({begin_line, std::max(begin_line, end_line)});
        }
        for (auto& part : parts)
        {
            if (part.frozen)
            {
                part.in_range = false;
                continue;
            }
            const auto first = line_at(starts, part.token.begin) + 1;
            const auto last = part.token.end > part.token.begin ? line_at(starts, part.token.end - 1) + 1 : first;
            part.in_range = std::ranges::any_of(active, [&](const LineRange& r)
            {
                return first <= r.end && last >= r.start;
            });
        }
        return true;
    }
    std::size_t error = 0;
};
}
Result format(
    std::string_view source,
    Language language,
    const Settings& settings,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges,
    bool explain
)
{
    Layout layout{source, language, settings};
    layout.trace = explain;
    if (settings.indent_size == 0 || settings.indent_size > 16 || settings.max_line_length == 0
        || settings.max_line_length > 10000 || settings.continuation == 0 || settings.continuation > 64
        || settings.between_functions > 16 || settings.between_types > 16 || settings.max_consecutive > 16
        || settings.preprocessor_indent_size == 0 || settings.preprocessor_indent_size > 16)
    {
        return layout.fail(0, "invalid formatting settings");
    }
    if (source.find('\0') != source.npos)
    {
        return layout.fail(source.find('\0'), "NUL byte in source");
    }
    if (language == Language::c)
    {
        for (auto i = source.find("??"); i != source.npos; i = source.find("??", i + 1))
        {
            if (i + 2 < source.size() && std::string_view("=/\'()!<>-").find(source[i + 2]) != source.npos)
            {
                return layout.fail(i, "C trigraphs are unsupported");
            }
        }
    }
    for (auto i = source.find('\\'); i != source.npos; i = source.find('\\', i + 1))
    {
        const auto after = source.find_first_not_of(" \t", i + 1);
        if (after != source.npos && after > i + 1 && has_line(source.substr(after, 1)))
        {
            return layout.fail(i, "escaped newline with trailing whitespace is unsupported");
        }
    }
    for (const auto& token : detail::lex(source, language))
    {
        if (token.kind != Kind::whitespace)
        {
            layout.parts.push_back({token, token.spelling(source)});
        }
    }
    const auto problem = layout.annotate();
    if (!problem.empty())
    {
        return layout.fail(layout.error, std::string(problem));
    }
    std::string range_error;
    if (!layout.apply_ranges(line_ranges, byte_ranges, range_error))
    {
        return layout.fail(0, std::move(range_error));
    }
    Layout::BraceInsertionPlan plan;
    const bool inserted_braces = settings.insert_control_braces && layout.prepare_brace_insertions(plan);
    std::string output;
    if (inserted_braces)
    {
        Layout second{plan.rewritten, language, settings};
        second.trace = explain;
        second.explain_source = source;
        second.explain_insertions = std::move(plan.explain_insertions);
        for (const auto& token : detail::lex(plan.rewritten, language))
        {
            if (token.kind != Kind::whitespace)
            {
                second.parts.push_back({token, token.spelling(plan.rewritten)});
            }
        }
        if (second.parts.size() != plan.inserted_is_open.size())
        {
            return layout.fail(0, "brace insertion token validation failed");
        }
        std::size_t orig_idx = 0;
        for (std::size_t idx = 0; idx < second.parts.size(); ++idx)
        {
            if (plan.inserted_is_open[idx])
            {
                if (!one_of(second.parts[idx].text, {"{", "}"}))
                {
                    return layout.fail(0, "brace insertion token validation failed");
                }
            }
            else
            {
                if (orig_idx >= layout.parts.size() || second.parts[idx].token.kind
                    != layout.parts[orig_idx].token.kind || second.parts[idx].text != layout.parts[orig_idx].text)
                {
                    return layout.fail(0, "brace insertion token validation failed");
                }
                ++orig_idx;
            }
        }
        if (orig_idx != layout.parts.size())
        {
            return layout.fail(0, "brace insertion token validation failed");
        }
        const auto second_problem = second.annotate();
        if (!second_problem.empty())
        {
            return layout.fail(0, "brace insertion produced invalid layout");
        }
        if (!line_ranges.empty() || !byte_ranges.empty())
        {
            for (std::size_t idx = 0; idx < second.parts.size(); ++idx)
            {
                second.parts[idx].in_range = plan.in_range[idx];
            }
        }
        output = second.render();
        second.align_output(output);
        second.sort_includes_output(output);
        second.reflow_comment_output(output);
        if (output != source && (layout.line_sensitive || second.line_sensitive))
        {
            return layout.fail(0, "line-dependent macro prevents formatting");
        }
        if (!second.validates(output))
        {
            return layout.fail(0, "formatted token validation failed");
        }
        if (explain)
        {
            for (const auto& item : second.explanations)
            {
                const bool seen = std::any_of(layout.explanations.begin(), layout.explanations.end(), [&](const auto& e)
                {
                    return e.line == item.line && e.column == item.column && e.rule == item.rule && e.setting
                        == item.setting;
                });
                if (!seen)
                {
                    layout.explanations.push_back(item);
                }
            }
        }
    }
    else
    {
        output = layout.render();
        layout.align_output(output);
        layout.sort_includes_output(output);
        layout.reflow_comment_output(output);
        if (output != source && layout.line_sensitive)
        {
            return layout.fail(0, "line-dependent macro prevents formatting");
        }
        if (!layout.validates(output))
        {
            return layout.fail(0, "formatted token validation failed");
        }
    }
    if (explain)
    {
        if (output == source)
        {
            layout.explanations.clear();
        }
        else if (layout.explanations.empty())
        {
            layout.explanations.push_back({1, 1, "untraced", "untraced"});
        }
        std::stable_sort(layout.explanations.begin(), layout.explanations.end(), [](const auto& a, const auto& b)
        {
            if (a.line != b.line)
            {
                return a.line < b.line;
            }
            if (a.column != b.column)
            {
                return a.column < b.column;
            }
            if (a.rule != b.rule)
            {
                return a.rule < b.rule;
            }
            return a.setting < b.setting;
        });
    }
    return {std::move(output), {}, std::move(layout.explanations)};
}

Result format(
    std::string_view source,
    Language language,
    const Settings& settings,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges
)
{
    return format(source, language, settings, line_ranges, byte_ranges, false);
}

Result format(std::string_view source, Language language, const Settings& settings)
{
    return format(source, language, settings, {}, {}, false);
}
}
