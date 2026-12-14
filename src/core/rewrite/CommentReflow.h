#pragma once

#include "core/lex/Lexer.h"

#include <optional>
#include <span>

namespace cstyle::detail
{
struct CommentEdit
{
    std::size_t begin;
    std::size_t end;
    std::string replacement;
    std::optional<std::size_t> source_offset;
};
// Offsets identify original tokens eligible for reflow and are empty for excluded tokens.
std::vector<CommentEdit> comment_reflow_edits(
    std::string_view bytes,
    Language language,
    const Settings& settings,
    std::span<const std::optional<std::size_t>> source_offsets
);
bool is_cstyle_marker(const Token& token, std::string_view bytes);
void append_comment_words(std::string_view raw, Kind kind, std::vector<std::string_view>& words);
}
