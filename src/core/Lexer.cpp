#include "Lexer.h"

#include <array>
#include <utility>

namespace cstyle::detail
{
namespace
{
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
struct Scanner
{
    std::string_view source;
    Language language;
    std::size_t pos = 0;
    bool at_line_start = true;
    bool malformed_directive = false;
    char at(std::size_t offset = 0) const
    {
        return pos + offset < source.size() ? source[pos + offset] : '\0';
    }

    bool starts(std::string_view prefix) const
    {
        return source.substr(pos).starts_with(prefix);
    }

    void consume_newline()
    {
        if (starts("\r\n"))
        {
            ++pos;
        }
        ++pos;
    }

    void logical_line(bool preprocessing = false)
    {
        while (pos < source.size())
        {
            if (at() == '\\' && newline(at(1)))
            {
                ++pos;
                consume_newline();
            }
            else if (preprocessing && starts("/*"))
            {
                const auto end = source.find("*/", pos + 2);
                if (end == source.npos)
                {
                    pos = source.size();
                    malformed_directive = true;
                }
                else
                {
                    pos = end + 2;
                }
            }
            else if (preprocessing && starts("//"))
            {
                preprocessing = false;
            }
            else if (preprocessing && (at() == '"' || at() == char(39)))
            {
                const auto quote = at();
                ++pos;
                while (pos < source.size() && !newline(at()) && at() != quote)
                {
                    if (at() == '\\' && pos + 1 < source.size())
                    {
                        ++pos;
                        if (newline(at()))
                        {
                            consume_newline();
                            continue;
                        }
                    }
                    ++pos;
                }
                if (at() == quote)
                {
                    ++pos;
                }
            }
            else if (newline(at()))
            {
                break;
            }
            else
            {
                ++pos;
            }
        }
    }

    Kind literal(std::string_view prefix)
    {
        const auto quote = prefix.back();
        pos += prefix.size();
        if (prefix.ends_with("R\""))
        {
            const auto begin = pos;
            while (pos < source.size() && pos - begin <= 16 && at() != '(' && !space(at()) && at() != ')' && at()
                != '\\' && at() != '\0')
            {
                ++pos;
            }
            if (at() != '(' || pos - begin > 16)
            {
                return Kind::invalid;
            }
            const auto delimiter = source.substr(begin, pos - begin);
            std::string close = ")";
            close.append(delimiter);
            close += '"';
            const auto end = source.find(close, pos + 1);
            pos = end == source.npos ? source.size() : end + close.size();
            if (end == source.npos)
            {
                return Kind::invalid;
            }
        }
        else
        {
            while (pos < source.size() && !newline(at()) && at() != quote)
            {
                if (at() == '\\')
                {
                    ++pos;
                    if (newline(at()))
                    {
                        consume_newline();
                        continue;
                    }
                    if (pos == source.size())
                    {
                        return Kind::invalid;
                    }
                }
                if (at() == '\0')
                {
                    return Kind::invalid;
                }
                ++pos;
            }
            if (at() != quote)
            {
                return Kind::invalid;
            }
            ++pos;
        }
        if (language == Language::cpp && alpha(at()))
        {
            while (word(at()))
            {
                ++pos;
            }
        }
        return Kind::literal;
    }

    Kind next()
    {
        if (pos == 0 && starts("\xef\xbb\xbf"))
        {
            pos += 3;
            return Kind::bom;
        }
        if (space(at()))
        {
            do
            {
                if (newline(at()))
                {
                    consume_newline();
                    at_line_start = true;
                }
                else
                {
                    ++pos;
                }
            } while (space(at()));
            return Kind::whitespace;
        }
        if (at() == '\\' && newline(at(1)))
        {
            ++pos;
            consume_newline();
            return Kind::splice;
        }
        if (starts("//"))
        {
            logical_line();
            return Kind::line_comment;
        }
        if (starts("/*"))
        {
            pos += 2;
            while (pos < source.size() && !starts("*/"))
            {
                if (newline(at()))
                {
                    at_line_start = true;
                }
                ++pos;
            }
            if (!starts("*/"))
            {
                return Kind::invalid;
            }
            pos += 2;
            return Kind::block_comment;
        }
        if (at_line_start && (at() == '#' || (starts("%:") && !starts("%:%:"))))
        {
            logical_line(true);
            at_line_start = false;
            return malformed_directive ? Kind::invalid : Kind::directive;
        }
        at_line_start = false;
        constexpr std::array raw = {"u8R\"", "uR\"", "UR\"", "LR\"", "R\""};
        if (language == Language::cpp)
        {
            for (const std::string_view prefix : raw)
            {
                if (starts(prefix))
                {
                    return literal(prefix);
                }
            }
        }
        constexpr std::array quoted = {"u8\"", "u\"", "U\"", "L\"", "\"", "u8'", "u'", "U'", "L'", "'"};
        for (const std::string_view prefix : quoted)
        {
            if (starts(prefix))
            {
                return literal(prefix);
            }
        }
        if (alpha(at()))
        {
            do
            {
                ++pos;
            } while (word(at()));
            return Kind::identifier;
        }
        if (digit(at()) || (at() == '.' && digit(at(1))))
        {
            const auto begin = pos++;
            while (true)
            {
                if (word(at()) || at() == '.' || (language == Language::cpp && at() == '\'' && word(at(1))))
                {
                    ++pos;
                }
                else if ((at() == '+' || at() == '-') && pos > begin && std::string_view("eEpP").find(source[pos - 1])
                    != source.npos)
                {
                    ++pos;
                }
                else
                {
                    break;
                }
            }
            return Kind::number;
        }
        constexpr std::array punctuation = {
            "%:%:",
            ">>=",
            "<<=",
            "<=>",
            "...",
            "->*",
            "##",
            "::",
            ".*",
            "->",
            "++",
            "--",
            "<<",
            ">>",
            "<=",
            ">=",
            "==",
            "!=",
            "&&",
            "||",
            "*=",
            "/=",
            "%=",
            "+=",
            "-=",
            "&=",
            "^=",
            "|=",
            "<:",
            ":>",
            "<%",
            "%>",
            "%:"
        };
        for (const std::string_view candidate : punctuation)
        {
            if (language == Language::c && (candidate == "<=>" || candidate == "->*" || candidate == "::" || candidate
                == ".*"))
            {
                continue;
            }
            if (language == Language::cpp && candidate == "<:" && starts("<::") && at(3) != ':' && at(3) != '>')
            {
                continue;
            }
            if (starts(candidate))
            {
                pos += candidate.size();
                return Kind::punctuation;
            }
        }
        const auto c = at();
        ++pos;
        return std::string_view("[](){}.,;:?~!+-*/%&|^<>=#").find(c) != source.npos ? Kind::punctuation : Kind::invalid;
    }
};
}
std::vector<Token> lex(std::string_view source, Language language)
{
    Scanner scanner{source, language};
    std::vector<Token> tokens;
    while (scanner.pos < source.size())
    {
        const auto begin = scanner.pos;
        const auto kind = scanner.next();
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
