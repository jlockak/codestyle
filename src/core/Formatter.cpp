#include "core/lex/Lexer.h"

namespace cstyle
{
Result round_trip(std::string_view source, Language language)
{
    Result result;
    for (const auto& token : detail::lex(source, language))
    {
        result.bytes.append(token.spelling(source));
        if (token.kind == detail::Kind::invalid)
        {
            result.diagnostics.push_back(detail::diagnostic(source, token.begin, "invalid token"));
        }
    }
    return result;
}
}
