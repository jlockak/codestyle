#pragma once

#include "cli/discovery/Files.h"

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle::cli
{
std::vector<std::string> split_segments(std::string_view text);
bool is_escaped_at(std::string_view text, std::size_t index);
IgnoreRule::Segment parse_segment(std::string_view raw);
bool rule_matches(const IgnoreRule& rule, const std::vector<std::string>& rel_segments, bool is_dir);
}
