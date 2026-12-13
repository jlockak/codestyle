#include "CommentReflow.h"
#include "Text.h"

#include <array>
#include <utility>

namespace cstyle::detail
{
namespace
{
using namespace std::literals;
std::string_view trim_horiz(std::string_view text)
{
    while (!text.empty() && is_horiz(text.front()))
    {
        text.remove_prefix(1);
    }
    while (!text.empty() && is_horiz(text.back()))
    {
        text.remove_suffix(1);
    }
    return text;
}

void append_words(std::string_view text, std::vector<std::string_view>& words)
{
    std::size_t i = 0;
    while (i < text.size())
    {
        while (i < text.size() && is_space_or_eol(text[i]))
        {
            ++i;
        }
        const auto start = i;
        while (i < text.size() && !is_space_or_eol(text[i]))
        {
            ++i;
        }
        if (i > start)
        {
            words.push_back(text.substr(start, i - start));
        }
    }
}

bool is_protected_comment_line(std::string_view body)
{
    constexpr std::array protected_prefixes{
        "clang-format"sv,
        "NOLINT"sv,
        "nolint"sv,
        "cstyle:"sv,
        "FALLTHROUGH"sv,
        "fallthrough"sv,
        "- "sv,
        "* "sv,
        "+ "sv,
        "|"sv,
        ">"sv,
        "```"sv,
        "@"sv,
        "\\"sv
    };
    if (body.empty() || std::ranges::any_of(protected_prefixes, [body](auto prefix)
    {
        return body.starts_with(prefix);
    }))
    {
        return true;
    }
    if (body.size() >= 3 && body.find_first_not_of("-_=*/#~+") == body.npos)
    {
        return true;
    }
    const auto end_digits = body.find_first_not_of("0123456789");
    if (end_digits == 0 || end_digits == body.npos)
    {
        return false;
    }
    const auto remainder = body.substr(end_digits);
    return remainder.starts_with(". ") || remainder.starts_with(") ");
}

std::vector<std::string> wrap_words(const std::vector<std::string_view>& words, std::size_t prefix_cols, unsigned width)
{
    std::vector<std::string> lines;
    std::string current;
    for (const auto word : words)
    {
        if (current.empty())
        {
            current.assign(word);
        }
        else if (prefix_cols + current.size() + 1 + word.size() <= width)
        {
            current += ' ';
            current.append(word);
        }
        else
        {
            lines.push_back(std::move(current));
            current.assign(word);
        }
    }
    if (!current.empty())
    {
        lines.push_back(std::move(current));
    }
    return lines;
}

std::string_view line_comment_delim(std::string_view raw)
{
    if (raw.size() >= 3 && (raw[2] == '/' || raw[2] == '!') && (raw.size() == 3 || is_space_or_eol(raw[3])))
    {
        return raw.substr(0, 3);
    }
    return raw.substr(0, 2);
}

std::string_view block_comment_delim(std::string_view raw)
{
    const auto body = raw.substr(2, raw.size() - 4);
    if (!body.empty() && (body.front() == '*' || body.front() == '!') && (body.size() == 1 || is_space_or_eol(body[1])))
    {
        return raw.substr(0, 3);
    }
    return raw.substr(0, 2);
}

std::string_view next_comment_line(std::string_view text, std::size_t& pos)
{
    const auto nl = text.find_first_of("\r\n", pos);
    const auto line = text.substr(pos, nl == text.npos ? text.npos : nl - pos);
    pos = nl == text.npos ? text.size() + 1 : nl + (text.substr(nl).starts_with("\r\n") ? 2 : 1);
    return line;
}

std::string_view strip_block_line(std::string_view line)
{
    line = trim_horiz(line);
    if (line.starts_with('*') && (line.size() == 1 || is_space_or_eol(line[1])))
    {
        line.remove_prefix(1);
    }
    return line;
}

bool is_indented_code(std::string_view body)
{
    return body.size() >= 2 && is_horiz(body[0]) && is_horiz(body[1]);
}

bool has_line_splice(std::string_view raw)
{
    return raw.find("\\\n") != raw.npos || raw.find("\\\r") != raw.npos;
}
struct CommentLine
{
    std::string_view raw;
    std::string_view body;
    bool prose;
    bool overflow;
    std::string_view trailing_eol = {};
};
std::vector<std::string> wrap_prose(
    std::span<const CommentLine> lines,
    const Settings& settings,
    std::size_t prefix_cols
)
{
    std::vector<std::string_view> words;
    for (const auto& line : lines)
    {
        append_words(line.body, words);
    }
    auto wrapped = wrap_words(words, prefix_cols, settings.max_line_length);
    if (!settings.join_comment_paragraphs && wrapped.size() <= 1)
    {
        wrapped.clear();
    }
    return wrapped;
}

template <typename Emit>
bool reflow_paragraphs(
    const std::vector<CommentLine>& lines,
    const Settings& settings,
    std::size_t prefix_cols,
    Emit emit
)
{
    bool changed = false;
    const std::span input(lines);
    for (std::size_t first = 0; first < input.size();)
    {
        const auto& line = lines[first];
        if (!line.prose || (!settings.join_comment_paragraphs && !line.overflow))
        {
            ++first;
            emit(line, std::nullopt, first < lines.size());
            continue;
        }
        const auto paragraph = input.subspan(first);
        const auto count = settings.join_comment_paragraphs ? std::ranges::find_if_not(paragraph, &CommentLine::prose)
            - paragraph.begin() : 1;
        const auto end = first + static_cast<std::size_t>(count);
        const auto wrapped = wrap_prose(input.subspan(first, end - first), settings, prefix_cols);
        const bool more = end < input.size();
        if (wrapped.empty())
        {
            emit(line, std::nullopt, more);
        }
        else
        {
            for (std::size_t i = 0; i < wrapped.size(); ++i)
            {
                emit(line, std::string_view(wrapped[i]), i + 1 < wrapped.size() || more);
            }
            changed = true;
        }
        first = end;
    }
    return changed;
}

std::vector<CommentLine> block_lines(std::string_view inner, const Settings& settings)
{
    std::vector<std::string_view> raw_lines;
    std::size_t pos = 0;
    while (pos <= inner.size())
    {
        raw_lines.push_back(next_comment_line(inner, pos));
    }
    // Preserve blocks with text on the opening or closing line.
    if (raw_lines.size() < 2 || !trim_horiz(raw_lines.front()).empty() || !trim_horiz(raw_lines.back()).empty())
    {
        return {};
    }
    std::vector<CommentLine> lines;
    for (std::size_t i = 1; i + 1 < raw_lines.size(); ++i)
    {
        const auto raw = raw_lines[i];
        auto stripped = strip_block_line(raw);
        const bool indented_code = is_indented_code(stripped);
        if (!stripped.empty() && is_horiz(stripped.front()))
        {
            stripped.remove_prefix(1);
        }
        const auto body = trim_horiz(stripped);
        const bool prose = !indented_code && !is_protected_comment_line(body);
        lines.push_back({stripped, body, prose, columns(raw, settings.indent_size) > settings.max_line_length});
    }
    return lines;
}

std::optional<std::string> reflow_single_line_block(
    std::string_view raw,
    std::string_view body,
    std::string_view open,
    std::string_view indent,
    const Settings& settings
)
{
    const auto indent_cols = columns(indent, settings.indent_size);
    if (indent_cols + raw.size() <= settings.max_line_length || is_protected_comment_line(trim_horiz(body)))
    {
        return {};
    }
    std::vector<std::string_view> words;
    append_words(body, words);
    const auto wrapped = wrap_words(words, indent_cols + 3, settings.max_line_length);
    if (wrapped.size() <= 1)
    {
        return {};
    }
    const auto eol = settings.crlf ? "\r\n"sv : "\n"sv;
    std::string rebuilt(open);
    for (const auto& line : wrapped)
    {
        rebuilt.append(eol);
        rebuilt.append(indent);
        rebuilt.append(" * ");
        rebuilt.append(line);
    }
    rebuilt.append(eol);
    rebuilt.append(indent);
    rebuilt.append(" */");
    return rebuilt;
}

std::optional<std::string> reflow_block_comment(std::string_view raw, std::string_view indent, const Settings& settings)
{
    constexpr std::array protected_tags{"clang-format"sv, "NOLINT"sv, "nolint"sv, "FALLTHROUGH"sv};
    if (raw.size() < 4 || has_line_splice(raw))
    {
        return {};
    }
    if (std::ranges::any_of(protected_tags, [raw](auto tag)
    {
        return raw.find(tag) != raw.npos;
    }))
    {
        return {};
    }
    const auto open = block_comment_delim(raw);
    const auto inner = raw.substr(open.size(), raw.size() - open.size() - 2);
    if (inner.find_first_of("\r\n") == inner.npos)
    {
        return reflow_single_line_block(raw, inner, open, indent, settings);
    }
    const auto lines = block_lines(inner, settings);
    const auto prefix_cols = columns(indent, settings.indent_size) + 3;
    const auto eol = settings.crlf ? "\r\n"sv : "\n"sv;
    std::string rebuilt(open);
    rebuilt.append(eol);
    const auto changed = reflow_paragraphs(lines, settings, prefix_cols, [&](
        const CommentLine& line,
        std::optional<std::string_view> wrapped,
        bool
    )
    {
        rebuilt.append(indent);
        if (line.body.empty())
        {
            rebuilt.append(" *");
        }
        else
        {
            rebuilt.append(" * ");
            rebuilt.append(wrapped.value_or(line.prose ? line.body : line.raw));
        }
        rebuilt.append(eol);
    });
    rebuilt.append(indent);
    rebuilt.append(" */");
    if (!changed || rebuilt == raw)
    {
        return {};
    }
    return rebuilt;
}
struct CommentReflow
{
    std::string_view bytes;
    const Settings& settings;
    std::vector<Token> tokens;
    std::vector<std::size_t> starts;
    std::span<const std::optional<std::size_t>> source_offsets;
    std::string_view indent_at(std::size_t offset) const
    {
        const auto start = starts[line_at(starts, offset)];
        return bytes.substr(start, offset - start);
    }

    bool standalone(std::size_t i) const
    {
        if (indent_at(tokens[i].begin).find_first_not_of(" \t") != bytes.npos)
        {
            return false;
        }
        const auto first = line_at(starts, tokens[i].begin);
        const auto last = line_at(starts, tokens[i].end - 1);
        if (i > 0 && line_at(starts, tokens[i - 1].end - 1) == first)
        {
            return false;
        }
        return i + 1 == tokens.size() || line_at(starts, tokens[i + 1].begin) != last;
    }

    bool eligible(std::size_t i) const
    {
        return (source_offsets.empty() || source_offsets[i].has_value()) && standalone(i);
    }

    std::size_t line_run_end(std::size_t first, std::string_view indent, std::string_view delim) const
    {
        auto prev_row = line_at(starts, tokens[first].begin);
        auto i = first + 1;
        for (; i < tokens.size() && tokens[i].kind == Kind::line_comment && eligible(i); ++i)
        {
            const auto raw = tokens[i].spelling(bytes);
            if (is_cstyle_marker(tokens[i], bytes) || line_comment_delim(raw) != delim)
            {
                break;
            }
            const auto row = line_at(starts, tokens[i].begin);
            if (row != prev_row + 1 || indent_at(tokens[i].begin) != indent)
            {
                break;
            }
            prev_row = row;
        }
        return i;
    }

    std::vector<CommentLine> line_comment_lines(
        std::size_t first,
        std::size_t end,
        std::size_t indent_cols,
        std::size_t delim_size
    ) const
    {
        std::vector<CommentLine> lines;
        for (auto i = first; i < end; ++i)
        {
            const auto raw = tokens[i].spelling(bytes);
            const auto body = raw.substr(delim_size);
            const auto trimmed = trim_horiz(body);
            const bool prose = !has_line_splice(raw) && !is_indented_code(body) && !is_protected_comment_line(trimmed);
            const bool overflow = indent_cols + raw.size() > settings.max_line_length;
            std::string_view sep;
            if (i + 1 < end)
            {
                const auto row = line_at(starts, tokens[i].begin);
                sep = bytes.substr(tokens[i].end, starts[row + 1] - tokens[i].end);
            }
            lines.push_back({raw, trimmed, prose, overflow, sep});
        }
        return lines;
    }

    std::optional<std::string> reflow_line_run(
        std::size_t first,
        std::size_t end,
        std::string_view indent,
        std::string_view delim
    ) const
    {
        const auto indent_cols = columns(indent, settings.indent_size);
        const auto lines = line_comment_lines(first, end, indent_cols, delim.size());
        const auto eol = settings.crlf ? "\r\n"sv : "\n"sv;
        std::string rebuilt;
        const auto changed = reflow_paragraphs(lines, settings, indent_cols + delim.size()
            + 1, [&](const CommentLine& line, std::optional<std::string_view> wrapped, bool has_next)
        {
            if (!rebuilt.empty())
            {
                rebuilt.append(indent);
            }
            if (wrapped)
            {
                rebuilt.append(delim);
                rebuilt.append(" ");
                rebuilt.append(*wrapped);
            }
            else
            {
                rebuilt.append(line.raw);
            }
            if (has_next)
            {
                rebuilt.append(wrapped ? eol : line.trailing_eol);
            }
        });
        const auto begin = tokens[first].begin;
        if (!changed || rebuilt == bytes.substr(begin, tokens[end - 1].end - begin))
        {
            return {};
        }
        return rebuilt;
    }

    std::size_t append_edit(std::size_t i, std::vector<CommentEdit>& result) const
    {
        const auto& token = tokens[i];
        const auto raw = token.spelling(bytes);
        const auto indent = indent_at(token.begin);
        auto end = i + 1;
        std::optional<std::string> replacement;
        if (token.kind == Kind::line_comment)
        {
            const auto delim = line_comment_delim(raw);
            end = line_run_end(i, indent, delim);
            replacement = reflow_line_run(i, end, indent, delim);
        }
        else
        {
            replacement = reflow_block_comment(raw, indent, settings);
        }
        if (replacement)
        {
            const auto offset = source_offsets.empty() ? std::nullopt : source_offsets[i];
            result.push_back({token.begin, tokens[end - 1].end, std::move(*replacement), offset});
        }
        return end;
    }

    std::vector<CommentEdit> edits() const
    {
        std::vector<CommentEdit> result;
        bool in_frozen = false;
        for (std::size_t i = 0; i < tokens.size();)
        {
            const auto& token = tokens[i];
            if (is_cstyle_marker(token, bytes) && standalone(i))
            {
                in_frozen = token.spelling(bytes).starts_with("// cstyle:off");
            }
            else if (!in_frozen && (token.kind == Kind::line_comment || token.kind == Kind::block_comment)
                && eligible(i))
            {
                i = append_edit(i, result);
                continue;
            }
            ++i;
        }
        return result;
    }
};
}
bool is_cstyle_marker(const Token& token, std::string_view bytes)
{
    if (token.kind != Kind::line_comment)
    {
        return false;
    }
    auto text = token.spelling(bytes);
    while (!text.empty() && is_horiz(text.back()))
    {
        text.remove_suffix(1);
    }
    return text == "// cstyle:off" || text == "// cstyle:on";
}

void append_comment_words(std::string_view raw, Kind kind, std::vector<std::string_view>& words)
{
    if (kind == Kind::line_comment)
    {
        const auto delim = line_comment_delim(raw);
        append_words(raw.substr(delim.size()), words);
        return;
    }
    if (raw.size() < 4)
    {
        return;
    }
    const auto delim = block_comment_delim(raw);
    const auto inner = raw.substr(delim.size(), raw.size() - delim.size() - 2);
    std::size_t pos = 0;
    append_words(next_comment_line(inner, pos), words);
    while (pos <= inner.size())
    {
        append_words(strip_block_line(next_comment_line(inner, pos)), words);
    }
}

std::vector<CommentEdit> comment_reflow_edits(
    std::string_view bytes,
    Language language,
    const Settings& settings,
    std::span<const std::optional<std::size_t>> source_offsets
)
{
    std::vector<Token> tokens;
    for (const auto& token : lex(bytes, language))
    {
        if (token.kind != Kind::whitespace)
        {
            tokens.push_back(token);
        }
    }
    // If an earlier pass changed the token count, there is no original token index to trace or filter by.
    if (tokens.size() != source_offsets.size())
    {
        source_offsets = {};
    }
    return CommentReflow{bytes, settings, std::move(tokens), line_starts(bytes), source_offsets}.edits();
}
}
