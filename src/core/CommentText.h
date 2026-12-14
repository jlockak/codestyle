#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::detail
{
std::string_view trim_horiz(std::string_view text);
void append_words(std::string_view text, std::vector<std::string_view>& words);
bool is_protected_comment_line(std::string_view body);
std::vector<std::string> wrap_words(
    const std::vector<std::string_view>& words,
    std::size_t prefix_cols,
    unsigned width
);
std::string_view line_comment_delim(std::string_view raw);
std::string_view block_comment_delim(std::string_view raw);
std::string_view next_comment_line(std::string_view text, std::size_t& pos);
std::string_view strip_block_line(std::string_view line);
bool is_indented_code(std::string_view body);
bool has_line_splice(std::string_view raw);
}
