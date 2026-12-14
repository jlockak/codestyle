#include "cli/discovery/Files.h"

#include <algorithm>
#include <ostream>
#include <vector>

namespace cstyle::cli
{
namespace
{
std::vector<std::string_view> lines(std::string_view bytes)
{
    std::vector<std::string_view> result;
    while (!bytes.empty())
    {
        const auto newline = bytes.find('\n');
        const auto count = newline == bytes.npos ? bytes.size() : newline + 1;
        result.push_back(bytes.substr(0, count));
        bytes.remove_prefix(count);
    }
    return result;
}

void line(std::ostream& out, char marker, std::string_view bytes)
{
    out << marker << bytes;
    if (!bytes.ends_with('\n'))
    {
        out << "\n\\ No newline at end of file\n";
    }
}

std::size_t common_prefix_len(const std::vector<std::string_view>& a, const std::vector<std::string_view>& b)
{
    std::size_t prefix = 0;
    while (prefix < a.size() && prefix < b.size() && a[prefix] == b[prefix])
    {
        ++prefix;
    }
    return prefix;
}

std::size_t common_suffix_len(
    const std::vector<std::string_view>& a,
    const std::vector<std::string_view>& b,
    std::size_t prefix
)
{
    std::size_t suffix = 0;
    while (suffix < a.size() - prefix && suffix < b.size() - prefix && a[a.size() - 1 - suffix] == b[b.size() - 1
        - suffix])
    {
        ++suffix;
    }
    return suffix;
}
}
void diff(std::ostream& out, std::string_view label, std::string_view before, std::string_view after)
{
    const auto old_lines = lines(before);
    const auto new_lines = lines(after);
    const auto prefix = common_prefix_len(old_lines, new_lines);
    const auto suffix = common_suffix_len(old_lines, new_lines, prefix);
    const auto begin = prefix > 3 ? prefix - 3 : 0;
    const auto context = std::min<std::size_t>(3, suffix);
    const auto old_end = old_lines.size() - suffix;
    const auto new_end = new_lines.size() - suffix;
    const auto old_count = old_end + context - begin;
    const auto new_count = new_end + context - begin;
    out << "--- a/" << label << "\n+++ b/" << label << '\n' << "@@ -" << begin + (old_count != 0) << ',' << old_count
        << " +" << begin + (new_count != 0) << ',' << new_count << " @@\n";
    for (auto i = begin; i < prefix; ++i)
    {
        line(out, ' ', old_lines[i]);
    }
    for (auto i = prefix; i < old_end; ++i)
    {
        line(out, '-', old_lines[i]);
    }
    for (auto i = prefix; i < new_end; ++i)
    {
        line(out, '+', new_lines[i]);
    }
    for (auto i = old_end; i < old_end + context; ++i)
    {
        line(out, ' ', old_lines[i]);
    }
}
}
