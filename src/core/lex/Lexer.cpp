#include "core/lex/Lexer.h"

#include <array>
#include <optional>
#include <utility>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
bool digit(char c)
{
    return c >= '0' && c <= '9';
}

bool alpha(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || static_cast<unsigned char>(c) >= 128;
}

bool word(char c)
{
    return alpha(c) || digit(c);
}

bool horizontal(char c)
{
    return c == ' ' || c == '\t' || c == '\v' || c == '\f';
}

bool newline(char c)
{
    return c == '\r' || c == '\n';
}

bool space(char c)
{
    return horizontal(c) || newline(c);
}
constexpr std::array cpp_raw_prefixes = {"u8R\""sv, "uR\""sv, "UR\""sv, "LR\""sv, "R\""sv};
constexpr std::array quoted_prefixes = {
    "u8\""sv,
    "u\""sv,
    "U\""sv,
    "L\""sv,
    "\""sv,
    "u8'"sv,
    "u'"sv,
    "U'"sv,
    "L'"sv,
    "'"sv,
};
constexpr std::array multi_punctuation = {
    "%:%:"sv,
    ">>="sv,
    "<<="sv,
    "<=>"sv,
    "..."sv,
    "->*"sv,
    "##"sv,
    "::"sv,
    ".*"sv,
    "->"sv,
    "++"sv,
    "--"sv,
    "<<"sv,
    ">>"sv,
    "<="sv,
    ">="sv,
    "=="sv,
    "!="sv,
    "&&"sv,
    "||"sv,
    "*="sv,
    "/="sv,
    "%="sv,
    "+="sv,
    "-="sv,
    "&="sv,
    "^="sv,
    "|="sv,
    "<:"sv,
    ":>"sv,
    "<%"sv,
    "%>"sv,
    "%:"sv,
};
struct LexState
{
    std::string_view source;
    Language language;
    std::size_t pos = 0;
    bool at_line_start = true;
    bool malformed_directive = false;
};
char peek(const LexState& s, std::size_t offset = 0)
{
    return s.pos + offset < s.source.size() ? s.source[s.pos + offset] : '\0';
}

bool starts(const LexState& s, std::string_view prefix)
{
    return s.source.substr(s.pos).starts_with(prefix);
}

void consume_newline(LexState& s)
{
    if (starts(s, "\r\n"))
    {
        ++s.pos;
    }
    ++s.pos;
}

void skip_directive_block_comment(LexState& s)
{
    const auto end = s.source.find("*/", s.pos + 2);
    if (end == s.source.npos)
    {
        s.pos = s.source.size();
        s.malformed_directive = true;
        return;
    }
    s.pos = end + 2;
}

void skip_directive_quote(LexState& s, char quote)
{
    ++s.pos;
    while (s.pos < s.source.size() && !newline(peek(s)) && peek(s) != quote)
    {
        if (peek(s) == '\\' && s.pos + 1 < s.source.size())
        {
            ++s.pos;
            if (newline(peek(s)))
            {
                consume_newline(s);
                continue;
            }
        }
        ++s.pos;
    }
    if (peek(s) == quote)
    {
        ++s.pos;
    }
}

bool step_preprocessing_token(LexState& s, bool& preprocessing)
{
    if (!preprocessing)
    {
        return false;
    }
    if (starts(s, "/*"))
    {
        skip_directive_block_comment(s);
        return true;
    }
    if (starts(s, "//"))
    {
        preprocessing = false;
        return true;
    }
    if (peek(s) == '"' || peek(s) == char(39))
    {
        skip_directive_quote(s, peek(s));
        return true;
    }
    return false;
}

void scan_logical_line(LexState& s, bool preprocessing = false)
{
    while (s.pos < s.source.size() && !newline(peek(s)))
    {
        if (peek(s) == '\\' && newline(peek(s, 1)))
        {
            ++s.pos;
            consume_newline(s);
            continue;
        }
        if (!step_preprocessing_token(s, preprocessing))
        {
            ++s.pos;
        }
    }
}

bool is_raw_delim_char(char c)
{
    return !space(c) && c != '(' && c != ')' && c != '\\' && c != '\0';
}

bool scan_raw_literal_body(LexState& s)
{
    const auto begin = s.pos;
    while (s.pos < s.source.size() && s.pos - begin <= 16 && is_raw_delim_char(peek(s)))
    {
        ++s.pos;
    }
    if (peek(s) != '(' || s.pos - begin > 16)
    {
        return false;
    }
    std::string close = ")";
    close.append(s.source.substr(begin, s.pos - begin));
    close += '"';
    const auto end = s.source.find(close, s.pos + 1);
    s.pos = end == s.source.npos ? s.source.size() : end + close.size();
    return end != s.source.npos;
}

bool scan_quoted_literal_body(LexState& s, char quote)
{
    while (s.pos < s.source.size() && !newline(peek(s)) && peek(s) != quote)
    {
        if (peek(s) == '\\')
        {
            ++s.pos;
            if (newline(peek(s)))
            {
                consume_newline(s);
                continue;
            }
            if (s.pos == s.source.size())
            {
                return false;
            }
        }
        if (peek(s) == '\0')
        {
            return false;
        }
        ++s.pos;
    }
    if (peek(s) != quote)
    {
        return false;
    }
    ++s.pos;
    return true;
}

Kind scan_literal(LexState& s, std::string_view prefix)
{
    const auto quote = prefix.back();
    s.pos += prefix.size();
    const bool ok = prefix.ends_with("R\"") ? scan_raw_literal_body(s) : scan_quoted_literal_body(s, quote);
    if (!ok)
    {
        return Kind::invalid;
    }
    if (s.language == Language::cpp && alpha(peek(s)))
    {
        while (word(peek(s)))
        {
            ++s.pos;
        }
    }
    return Kind::literal;
}

Kind scan_whitespace(LexState& s)
{
    do
    {
        if (newline(peek(s)))
        {
            consume_newline(s);
            s.at_line_start = true;
        }
        else
        {
            ++s.pos;
        }
    } while (space(peek(s)));
    return Kind::whitespace;
}

Kind scan_block_comment(LexState& s)
{
    s.pos += 2;
    while (s.pos < s.source.size() && !starts(s, "*/"))
    {
        if (newline(peek(s)))
        {
            s.at_line_start = true;
        }
        ++s.pos;
    }
    if (!starts(s, "*/"))
    {
        return Kind::invalid;
    }
    s.pos += 2;
    return Kind::block_comment;
}

std::optional<Kind> scan_prefixed_literal(LexState& s)
{
    if (s.language == Language::cpp)
    {
        for (const std::string_view prefix : cpp_raw_prefixes)
        {
            if (starts(s, prefix))
            {
                return scan_literal(s, prefix);
            }
        }
    }
    for (const std::string_view prefix : quoted_prefixes)
    {
        if (starts(s, prefix))
        {
            return scan_literal(s, prefix);
        }
    }
    return {};
}

bool is_number_continuation(const LexState& s, std::size_t begin)
{
    const auto c = peek(s);
    if (word(c) || c == '.' || (s.language == Language::cpp && c == '\'' && word(peek(s, 1))))
    {
        return true;
    }
    return (c == '+' || c == '-') && s.pos > begin && std::string_view("eEpP").find(s.source[s.pos - 1])
        != s.source.npos;
}

Kind scan_number(LexState& s)
{
    const auto begin = s.pos++;
    while (is_number_continuation(s, begin))
    {
        ++s.pos;
    }
    return Kind::number;
}

bool skip_punctuation_candidate(const LexState& s, std::string_view candidate)
{
    if (s.language == Language::c && (candidate == "<=>" || candidate == "->*" || candidate == "::" || candidate
        == ".*"))
    {
        return true;
    }
    return s.language == Language::cpp && candidate == "<:" && starts(s, "<::") && peek(s, 3) != ':' && peek(s, 3)
        != '>';
}

Kind scan_punctuation(LexState& s)
{
    for (const std::string_view candidate : multi_punctuation)
    {
        if (!skip_punctuation_candidate(s, candidate) && starts(s, candidate))
        {
            s.pos += candidate.size();
            return Kind::punctuation;
        }
    }
    const auto c = peek(s);
    ++s.pos;
    return std::string_view("[](){}.,;:?~!+-*/%&|^<>=#").find(c) != s.source.npos ? Kind::punctuation : Kind::invalid;
}

std::optional<Kind> scan_directive_or_comment(LexState& s)
{
    if (starts(s, "//"))
    {
        scan_logical_line(s);
        return Kind::line_comment;
    }
    if (starts(s, "/*"))
    {
        return scan_block_comment(s);
    }
    if (s.at_line_start && (peek(s) == '#' || (starts(s, "%:") && !starts(s, "%:%:"))))
    {
        scan_logical_line(s, true);
        s.at_line_start = false;
        return s.malformed_directive ? Kind::invalid : Kind::directive;
    }
    return std::nullopt;
}

std::optional<Kind> scan_leading_or_trivia(LexState& s)
{
    if (s.pos == 0 && starts(s, "\xef\xbb\xbf"))
    {
        s.pos += 3;
        return Kind::bom;
    }
    if (space(peek(s)))
    {
        return scan_whitespace(s);
    }
    if (peek(s) == '\\' && newline(peek(s, 1)))
    {
        ++s.pos;
        consume_newline(s);
        return Kind::splice;
    }
    return scan_directive_or_comment(s);
}

Kind next_token(LexState& s)
{
    if (const auto trivia = scan_leading_or_trivia(s))
    {
        return *trivia;
    }
    s.at_line_start = false;
    if (const auto lit = scan_prefixed_literal(s))
    {
        return *lit;
    }
    if (alpha(peek(s)))
    {
        do
        {
            ++s.pos;
        } while (word(peek(s)));
        return Kind::identifier;
    }
    if (digit(peek(s)) || (peek(s) == '.' && digit(peek(s, 1))))
    {
        return scan_number(s);
    }
    return scan_punctuation(s);
}
}
std::vector<Token> lex(std::string_view source, Language language)
{
    LexState scanner{source, language};
    std::vector<Token> tokens;
    while (scanner.pos < source.size())
    {
        const auto begin = scanner.pos;
        const auto kind = next_token(scanner);
        tokens.push_back({kind, begin, scanner.pos});
    }
    return tokens;
}

Diagnostic diagnostic(std::string_view source, std::size_t offset, std::string message)
{
    std::size_t line = 1;
    std::size_t column = 1;
    for (std::size_t i = 0; i < offset; ++i)
    {
        if (newline(source[i]))
        {
            if (source[i] == '\r' && i + 1 < offset && source[i + 1] == '\n')
            {
                ++i;
            }
            ++line;
            column = 1;
        }
        else
        {
            ++column;
        }
    }
    return {offset, line, column, std::move(message)};
}
}
