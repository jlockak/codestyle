#include "core/rewrite/CommentText.h"
#include "core/lex/Text.h"

#include <algorithm>
#include <array>

namespace cstyle::detail
{
using namespace std::literals;
std::string_view trim_horiz(std::string_view text)
{
    while (!text.empty() && is_horiz(text.front()))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_horiz(text.back()))
    {
        text.remove_suffix(1);
    }
    return text;
}

void append_words(std::string_view text, std::vector<std::string_view>& words)
{
    std::size_t i = 0;
    while (i < text.size())
    {
        while (i < text.size() && is_space_or_eol(text[i]))
        {
            ++i;
        }
        const auto start = i;
        while (i < text.size() && !is_space_or_eol(text[i]))
        {
            ++i;
        }
        if (i > start)
        {
            words.push_back(text.substr(start, i - start));
        }
    }
}

bool is_protected_comment_line(std::string_view body)
{
    constexpr std::array protected_prefixes{
        "clang-format"sv,
        "NOLINT"sv,
        "nolint"sv,
        "cstyle:"sv,
        "FALLTHROUGH"sv,
        "fallthrough"sv,
        "- "sv,
        "* "sv,
        "+ "sv,
        "|"sv,
        ">"sv,
        "```"sv,
        "@"sv,
        "\\"sv
    };
    if (body.empty() || std::ranges::any_of(protected_prefixes, [body](auto prefix)
    {
        return body.starts_with(prefix);
    }))
    {
        return true;
    }
    if (body.size() >= 3 && body.find_first_not_of("-_=*/#~+") == body.npos)
    {
        return true;
    }
    const auto end_digits = body.find_first_not_of("0123456789");
    if (end_digits == 0 || end_digits == body.npos)
    {
        return false;
    }
    const auto remainder = body.substr(end_digits);
    return remainder.starts_with(". ") || remainder.starts_with(") ");
}

std::vector<std::string> wrap_words(const std::vector<std::string_view>& words, std::size_t prefix_cols, unsigned width)
{
    std::vector<std::string> lines;
    std::string current;
    for (const auto word : words)
    {
        if (current.empty())
        {
            current.assign(word);
        }
        else if (prefix_cols + current.size() + 1 + word.size() <= width)
        {
            current += ' ';
            current.append(word);
        }
        else
        {
            lines.push_back(std::move(current));
            current.assign(word);
        }
    }
    if (!current.empty())
    {
        lines.push_back(std::move(current));
    }
    return lines;
}

std::string_view line_comment_delim(std::string_view raw)
{
    if (raw.size() >= 3 && (raw[2] == '/' || raw[2] == '!') && (raw.size() == 3 || is_space_or_eol(raw[3])))
    {
        return raw.substr(0, 3);
    }
    return raw.substr(0, 2);
}

std::string_view block_comment_delim(std::string_view raw)
{
    const auto body = raw.substr(2, raw.size() - 4);
    if (!body.empty() && (body.front() == '*' || body.front() == '!') && (body.size() == 1 || is_space_or_eol(body[1])))
    {
        return raw.substr(0, 3);
    }
    return raw.substr(0, 2);
}

std::string_view next_comment_line(std::string_view text, std::size_t& pos)
{
    const auto nl = text.find_first_of("\r\n", pos);
    const auto line = text.substr(pos, nl == text.npos ? text.npos : nl - pos);
    pos = nl == text.npos ? text.size() + 1 : nl + (text.substr(nl).starts_with("\r\n") ? 2 : 1);
    return line;
}

std::string_view strip_block_line(std::string_view line)
{
    line = trim_horiz(line);
    if (line.starts_with('*') && (line.size() == 1 || is_space_or_eol(line[1])))
    {
        line.remove_prefix(1);
    }
    return line;
}

bool is_indented_code(std::string_view body)
{
    return body.size() >= 2 && is_horiz(body[0]) && is_horiz(body[1]);
}

bool has_line_splice(std::string_view raw)
{
    return raw.find("\\\n") != raw.npos || raw.find("\\\r") != raw.npos;
}
}
