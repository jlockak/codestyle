#pragma once

#include "cstyle/Formatter.h"

namespace cstyle::detail
{
enum class Kind
{
    bom, whitespace, identifier, number, punctuation, literal, line_comment, block_comment, directive, splice, invalid
};

struct Token
{
    Kind kind;
    std::size_t begin;
    std::size_t end;
    std::string_view spelling(std::string_view source) const
    {
        return source.substr(begin, end - begin);
    }
};
std::vector<Token> lex(std::string_view source, Language language);
Diagnostic diagnostic(std::string_view source, std::size_t offset, std::string message);
}
