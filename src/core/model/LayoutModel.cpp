#include "core/model/LayoutModel.h"

#include "core/lex/Text.h"

#include <algorithm>

namespace cstyle::detail
{
using namespace std::literals;
bool one_of(std::string_view value, std::initializer_list<std::string_view> choices)
{
    return std::find(choices.begin(), choices.end(), value) != choices.end();
}

bool has_line(std::string_view text)
{
    return text.find_first_of("\r\n") != text.npos;
}

bool comment(const Part& part)
{
    return part.token.kind == Kind::line_comment || part.token.kind == Kind::block_comment;
}

bool control(std::string_view text)
{
    return one_of(text, {"if", "for", "while", "switch", "catch", "__except"});
}

bool type_word(std::string_view text)
{
    return one_of(
        text,
        {
            "void",
            "bool",
            "char",
            "char8_t",
            "char16_t",
            "char32_t",
            "wchar_t",
            "int",
            "short",
            "long",
            "float",
            "double",
            "unsigned",
            "signed",
            "const",
            "volatile",
            "struct",
            "union",
            "enum",
            "class",
            "_Bool",
            "_Atomic",
            "auto",
            "decltype",
            "typename",
            "typedef",
            "static",
            "constexpr",
            "inline",
            "extern",
            "register",
            "mutable"
        }
    );
}

bool block(Scope scope)
{
    return scope != Scope::none && scope != Scope::initializer;
}

std::size_t line_prefix(std::string_view bytes, std::size_t offset)
{
    while (offset != 0 && !has_line(bytes.substr(offset - 1, 1)))
    {
        --offset;
    }
    return offset;
}

std::string directive_body(std::string_view text)
{
    text.remove_prefix(text.starts_with('%') ? 2 : 1);
    std::string result;
    for (std::size_t i = 0; i < text.size(); ++i)
    {
        if (text[i] == '\\' && i + 1 < text.size() && has_line(text.substr(i + 1, 1)))
        {
            ++i;
            if (text.substr(i).starts_with("\r\n"))
            {
                ++i;
            }
            continue;
        }
        result.push_back(text[i]);
    }
    return result;
}

std::vector<std::string_view> directive_words(std::string_view body, Language language)
{
    std::vector<std::string_view> words;
    for (const auto& token : lex(body, language))
    {
        if (token.kind != Kind::whitespace && token.kind != Kind::block_comment && token.kind != Kind::line_comment)
        {
            words.push_back(token.spelling(body));
        }
    }
    return words;
}

std::string ascii_lower(std::string_view text)
{
    std::string out(text);
    for (char& c : out)
    {
        if (c >= 'A' && c <= 'Z')
        {
            c += 'a' - 'A';
        }
    }
    return out;
}

bool extract_include_path(std::string_view body, std::size_t pos, std::string& header, bool& angled)
{
    while (pos < body.size() && is_horiz(body[pos]))
    {
        ++pos;
    }
    if (pos >= body.size() || (body[pos] != '"' && body[pos] != '<'))
    {
        return false;
    }
    const char closer = body[pos] == '"' ? '"' : '>';
    const auto close = body.find(closer, pos + 1);
    if (close == body.npos)
    {
        return false;
    }
    angled = closer == '>';
    header = body.substr(pos + 1, close - pos - 1);
    return true;
}

bool parse_include_directive(std::string_view raw, Language language, std::string& header, bool& angled)
{
    if (raw.find("\\\n") != raw.npos || raw.find("\\\r") != raw.npos)
    {
        return false;
    }
    const auto body = directive_body(raw);
    const auto words = directive_words(body, language);
    if (words.empty() || words.front() != "include")
    {
        return false;
    }
    const auto kw = body.find("include");
    return kw != body.npos && extract_include_path(body, kw + 7, header, angled);
}

std::string normalize_directive(std::string_view raw, PreprocessorIndent pp_indent)
{
    if (pp_indent != PreprocessorIndent::after_hash || !raw.starts_with('#'))
    {
        return std::string(raw);
    }
    std::size_t pos = 1;
    while (pos < raw.size() && (raw[pos] == ' ' || raw[pos] == '\t'))
    {
        ++pos;
    }
    if (pos == raw.size() || raw[pos] == '\\' || has_line(raw.substr(pos, 1)))
    {
        return std::string(raw);
    }
    std::string result = "#";
    result.append(raw.substr(pos));
    return result;
}

std::string_view comment_ending(std::string_view bytes)
{
    return bytes.starts_with("\r\n") ? bytes.substr(0, 2) : bytes.substr(0, 1);
}

unsigned line_breaks(std::string_view bytes)
{
    unsigned lines = 0;
    for (std::size_t j = 0; j < bytes.size(); ++j)
    {
        if (bytes[j] == '\n' || bytes[j] == '\r')
        {
            ++lines;
            if (bytes[j] == '\r' && bytes.substr(j).starts_with("\r\n"))
            {
                ++j;
            }
        }
    }
    return lines;
}

std::string_view range_enter_prefix(std::string_view bytes)
{
    const auto pos = bytes.find_last_of("\r\n");
    return pos == bytes.npos ? bytes : bytes.substr(0, pos + 1);
}

std::string_view range_exit_suffix(std::string_view bytes)
{
    const auto pos = bytes.find_first_of("\r\n");
    return pos == bytes.npos ? bytes : bytes.substr(pos);
}

std::string_view part_text(const std::vector<Part>& parts, std::size_t index)
{
    return index < parts.size() ? parts[index].text : ""sv;
}

std::string_view part_gap(std::string_view source, const std::vector<Part>& parts, std::size_t index)
{
    const auto begin = index == 0 ? 0 : parts[index - 1].token.end;
    const auto end = index == parts.size() ? source.size() : parts[index].token.begin;
    return source.substr(begin, end - begin);
}

bool preserves_preprocessor_gap(const Part& left, const Part& right, const Settings& settings)
{
    if (settings.preprocessor_indent != PreprocessorIndent::preserve)
    {
        return false;
    }
    return right.token.kind == Kind::directive || left.token.kind == Kind::directive;
}

bool preserve_part_gap(std::string_view source, const std::vector<Part>& parts, const Settings& settings, std::size_t i)
{
    const auto& left = parts[i - 1];
    const auto& right = parts[i];
    if (right.frozen || left.frozen || (!left.in_range && !right.in_range))
    {
        return true;
    }
    if (preserves_preprocessor_gap(left, right, settings))
    {
        return true;
    }
    return left.in_range != right.in_range && !has_line(part_gap(source, parts, i)) && left.token.kind != Kind::bom;
}

bool is_code_part(const Part& part)
{
    return !part.linkage_token && !part.macro_wrapper && !comment(part) && part.token.kind != Kind::directive
        && part.token.kind != Kind::bom;
}

std::size_t previous_code(const std::vector<Part>& parts, std::size_t index)
{
    if (index > parts.size())
    {
        return missing;
    }
    while (index > 0)
    {
        --index;
        if (is_code_part(parts[index]))
        {
            return index;
        }
    }
    return missing;
}

std::size_t next_code(const std::vector<Part>& parts, std::size_t index)
{
    while (++index < parts.size())
    {
        if (is_code_part(parts[index]))
        {
            return index;
        }
    }
    return missing;
}

std::size_t control_head(const std::vector<Part>& parts, Language language, std::size_t close_paren)
{
    if (close_paren >= parts.size() || part_text(parts, close_paren) != ")" || parts[close_paren].match == missing)
    {
        return missing;
    }
    auto head = previous_code(parts, parts[close_paren].match);
    if (head != missing && language == Language::cpp && part_text(parts, head) == "constexpr"
        && part_text(parts, previous_code(parts, head)) == "if")
    {
        head = previous_code(parts, head);
    }
    return head;
}

bool span_safe(const std::vector<Part>& parts, std::size_t first, std::size_t last)
{
    for (auto k = first; k <= last; ++k)
    {
        if (parts[k].excluded || parts[k].linkage_token || parts[k].macro_wrapper || parts[k].token.kind
            == Kind::directive)
        {
            return false;
        }
    }
    return true;
}

std::size_t angle_opener(const std::vector<Part>& parts, std::size_t close)
{
    unsigned depth = 0;
    for (auto j = close; j != missing; j = previous_code(parts, j))
    {
        const auto token = part_text(parts, j);
        if (token == ">")
        {
            ++depth;
        }
        else if (token == ">>")
        {
            depth += 2;
        }
        else if (token == "<")
        {
            if (depth <= 1)
            {
                return j;
            }
            --depth;
        }
        else if (one_of(token, {")", "]", "}"}) && parts[j].match != missing)
        {
            j = parts[j].match;
        }
        else if (one_of(token, {";", "{", "(", "["}))
        {
            return missing;
        }
    }
    return missing;
}

bool qualified_type(const std::vector<Part>& parts, std::size_t index)
{
    const auto parent = parts[index].parent;
    bool evidence = false;
    for (auto i = index; i > 0;)
    {
        --i;
        const auto token = part_text(parts, i);
        if (parts[i].parent != parent || one_of(token, {",", ";", "{", "}"}))
        {
            return evidence;
        }
        if (parts[i].angle)
        {
            continue;
        }
        if (token == "::")
        {
            evidence = true;
            continue;
        }
        if (parts[i].token.kind != Kind::identifier && parts[i].role != Role::declarator)
        {
            return false;
        }
        if (one_of(token, {"return", "co_return", "throw", "case", "delete", "new"}))
        {
            return false;
        }
    }
    return evidence;
}

unsigned scope_indent(const Settings& settings, const Part& part)
{
    if (part.scope == Scope::initializer)
    {
        return 0;
    }
    if (part.scope == Scope::namespc)
    {
        return settings.indent_namespaces;
    }
    if (part.switch_scope)
    {
        return settings.indent_cases;
    }
    return 1;
}

std::size_t indent_width(const Settings& settings, const Part& part)
{
    if (part.token.kind == Kind::directive)
    {
        switch (settings.preprocessor_indent)
        {
            case PreprocessorIndent::preserve:
            case PreprocessorIndent::none:
            case PreprocessorIndent::after_hash:
                return 0;
            case PreprocessorIndent::before_hash:
                return static_cast<std::size_t>(part.pp_depth) * settings.preprocessor_indent_size;
            case PreprocessorIndent::code:
                return static_cast<std::size_t>(part.indent) * settings.indent_size;
        }
    }
    return static_cast<std::size_t>(part.indent) * settings.indent_size;
}

bool all_in_range(const std::vector<Part>& parts, std::size_t first, std::size_t last)
{
    for (auto k = first; k <= last; ++k)
    {
        if (!parts[k].in_range)
        {
            return false;
        }
    }
    return true;
}

bool is_line_marker(std::string_view source, const Part& part)
{
    const auto begin = line_prefix(source, part.token.begin);
    return source.substr(begin, part.token.begin - begin).find_first_not_of(" \t") == source.npos;
}

bool would_join(Language language, const Part& left, const Part& right)
{
    std::string joined(left.text);
    joined += right.text;
    const auto tokens = lex(joined, language);
    return tokens.size() != 2 || tokens.front().end != left.text.size() || tokens.front().kind != left.token.kind
        || tokens.back().kind != right.token.kind;
}
}
