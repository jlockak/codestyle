#include "cli/discovery/IgnoreMatch.h"

#include <cctype>

namespace cstyle::cli
{
namespace
{
char normalize_char(char ch)
{
#ifdef _WIN32
    return static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
#else
    return ch;
#endif
}

bool token_matches(const IgnoreRule::Token& token, char ch)
{
    if (token.kind == IgnoreRule::Token::Kind::question)
    {
        return true;
    }
    return token.kind == IgnoreRule::Token::Kind::literal && normalize_char(token.ch) == normalize_char(ch);
}

bool match_segment(const std::vector<IgnoreRule::Token>& tokens, std::string_view text)
{
    std::size_t ti = 0;
    std::size_t si = 0;
    std::size_t star_idx = tokens.size();
    std::size_t match_si = 0;
    while (si < text.size())
    {
        if (ti < tokens.size() && token_matches(tokens[ti], text[si]))
        {
            ++ti;
            ++si;
        }
        else if (ti < tokens.size() && tokens[ti].kind == IgnoreRule::Token::Kind::star)
        {
            star_idx = ti++;
            match_si = si;
        }
        else if (star_idx < tokens.size())
        {
            ti = star_idx + 1;
            si = ++match_si;
        }
        else
        {
            return false;
        }
    }
    while (ti < tokens.size() && tokens[ti].kind == IgnoreRule::Token::Kind::star)
    {
        ++ti;
    }
    return ti == tokens.size();
}

bool match_segments_rec(
    const std::vector<IgnoreRule::Segment>& pat,
    std::size_t pi,
    const std::vector<std::string>& target,
    std::size_t ti,
    std::size_t t_end
)
{
    while (pi < pat.size())
    {
        if (pat[pi].double_star)
        {
            while (pi + 1 < pat.size() && pat[pi + 1].double_star)
            {
                ++pi;
            }
            if (pi + 1 == pat.size())
            {
                return true;
            }
            for (std::size_t k = ti; k <= t_end; ++k)
            {
                if (match_segments_rec(pat, pi + 1, target, k, t_end))
                {
                    return true;
                }
            }
            return false;
        }
        if (ti >= t_end || !match_segment(pat[pi].tokens, target[ti]))
        {
            return false;
        }
        ++pi;
        ++ti;
    }
    return ti == t_end;
}

bool rule_matches_prefix(const IgnoreRule& rule, const std::vector<std::string>& rel_segments, std::size_t prefix_len)
{
    if (rule.anchored)
    {
        return match_segments_rec(rule.segments, 0, rel_segments, 0, prefix_len);
    }
    if (rule.segments.size() != 1)
    {
        return false;
    }
    return rule.segments[0].double_star || match_segment(rule.segments[0].tokens, rel_segments[prefix_len - 1]);
}
}
std::vector<std::string> split_segments(std::string_view text)
{
    std::vector<std::string> segments;
    std::size_t pos = 0;
    while (pos < text.size())
    {
        while (pos < text.size() && text[pos] == '/')
        {
            ++pos;
        }
        if (pos >= text.size())
        {
            break;
        }
        const auto next = text.find('/', pos);
        const auto len = next == text.npos ? text.size() - pos : next - pos;
        const auto seg = text.substr(pos, len);
        if (seg != ".")
        {
            segments.emplace_back(seg);
        }
        pos += len;
    }
    return segments;
}

bool is_escaped_at(std::string_view text, std::size_t index)
{
    std::size_t slashes = 0;
    while (index > 0 && text[index - 1] == '\\')
    {
        ++slashes;
        --index;
    }
    return (slashes % 2) == 1;
}

IgnoreRule::Segment parse_segment(std::string_view raw)
{
    IgnoreRule::Segment segment;
    if (raw == "**")
    {
        segment.double_star = true;
        return segment;
    }
    for (std::size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] == '\\' && i + 1 < raw.size())
        {
            segment.tokens.push_back({IgnoreRule::Token::Kind::literal, raw[++i]});
        }
        else if (raw[i] == '*')
        {
            // Collapse consecutive '*' (including '**' inside a non-standalone segment).
            if (segment.tokens.empty() || segment.tokens.back().kind != IgnoreRule::Token::Kind::star)
            {
                segment.tokens.push_back({IgnoreRule::Token::Kind::star, '*'});
            }
        }
        else if (raw[i] == '?')
        {
            segment.tokens.push_back({IgnoreRule::Token::Kind::question, '?'});
        }
        else
        {
            segment.tokens.push_back({IgnoreRule::Token::Kind::literal, raw[i]});
        }
    }
    return segment;
}

bool rule_matches(const IgnoreRule& rule, const std::vector<std::string>& rel_segments, bool is_dir)
{
    if (rel_segments.empty() || rule.segments.empty())
    {
        return false;
    }
    for (std::size_t prefix_len = 1; prefix_len <= rel_segments.size(); ++prefix_len)
    {
        const bool prefix_is_dir = (prefix_len < rel_segments.size()) || is_dir;
        if (rule.dir_only && !prefix_is_dir)
        {
            continue;
        }
        if (rule_matches_prefix(rule, rel_segments, prefix_len))
        {
            return true;
        }
    }
    return false;
}
}
