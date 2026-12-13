#include "../src/core/Lexer.h"

#include <initializer_list>
#include <iostream>

using cstyle::detail::Kind;
bool spans(std::string_view bytes, std::initializer_list<Kind> kinds, bool valid = true)
{
    const auto tokens = cstyle::detail::lex(bytes, cstyle::Language::cpp);
    if (tokens.size() != kinds.size())
    {
        return false;
    }
    auto expected = kinds.begin();
    std::size_t end = 0;
    for (const auto& token : tokens)
    {
        if (token.begin != end || token.end <= end || token.end > bytes.size() || token.kind != *expected++)
        {
            return false;
        }
        end = token.end;
    }
    const auto result = cstyle::round_trip(bytes, cstyle::Language::cpp);
    return end == bytes.size() && result.bytes == bytes && result.safe() == valid;
}

int main()
{
    using enum Kind;
    if (spans("", {}) && spans("\xef\xbb\xbf#define X \\\r\n  2\r\n", {bom, directive, whitespace})
        && spans(
            "name 0x1p-24 1'000 >>= L'x' u8\"ok\" u8R\"END(a\r\n b)END\"",
            {
                identifier,
                whitespace,
                number,
                whitespace,
                number,
                whitespace,
                punctuation,
                whitespace,
                literal,
                whitespace,
                literal,
                whitespace,
                literal
            }
        )
        && spans(
            "/* a\r\nb */ // c\\\r\nd\r\nx\\\ny",
            {block_comment, whitespace, line_comment, whitespace, identifier, splice, identifier}
        )
        && spans(
            "x @ \"unfinished\n/*unfinished",
            {identifier, whitespace, invalid, whitespace, invalid, whitespace, invalid},
            false
        ))
    {
        return 0;
    }
    std::cerr << "Lexer span or round-trip check failed\n";
    return 1;
}
