#pragma once

#include "core/lex/Lexer.h"
#include "core/Formatter.h"

#include <cstddef>
#include <initializer_list>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace cstyle::detail
{
constexpr auto missing = std::numeric_limits<std::size_t>::max();
enum class Scope
{
    none, function, control, type, enumeration, namespc, lambda, initializer, requires_body
};

enum class Role
{
    ordinary, binary, prefix, postfix, declarator
};

enum class Definition
{
    none, function, type
};

enum class ListKind
{
    template_parameters, template_arguments, function_parameters, call_arguments, constructor_initializers, base_classes, braced_initializers, enum_members
};

struct List
{
    ListKind kind;
    std::size_t close;
    std::vector<std::size_t> item_starts;
};

struct Part
{
    Token token;
    std::string_view text;
    std::size_t match = missing;
    std::size_t parent = missing;
    std::size_t angle_close = missing;
    Scope scope = Scope::none;
    Role role = Role::ordinary;
    unsigned indent = 0;
    unsigned pp_depth = 0;
    bool frozen = false;
    bool excluded = false;
    bool in_range = true;
    bool angle = false;
    bool template_head = false;
    bool label = false;
    bool switch_scope = false;
    bool active_case = false;
    bool unbraced = false;
    bool cast = false;
    bool linkage_token = false;
    bool macro_wrapper = false;
    bool ternary_operator = false;
    bool inheritance_colon = false;
    bool compact_brace = false;
    std::size_t linkage_mate = missing;
    Definition definition_start = Definition::none;
    Definition definition_end = Definition::none;
};

struct LayoutContext
{
    std::string_view source;
    Language language;
    const Settings& settings;
    std::vector<Part> parts;
    std::vector<std::optional<List>> classified_lists;
    std::size_t first_off = missing;
    std::vector<std::size_t> frozen_stack;
    std::vector<std::string> macros;
    std::vector<std::string> stmt_macros;
    std::vector<std::string_view> type_names;
    bool line_sensitive = false;
    bool trace = false;
    std::string_view explain_source;
    std::vector<std::pair<std::size_t, std::size_t>> explain_insertions;
    mutable std::vector<Explanation> explanations;
    std::size_t error = 0;
};
bool one_of(std::string_view value, std::initializer_list<std::string_view> choices);
bool has_line(std::string_view text);
bool comment(const Part& part);
bool control(std::string_view text);
bool type_word(std::string_view text);
bool block(Scope scope);
std::size_t line_prefix(std::string_view bytes, std::size_t offset);
std::string directive_body(std::string_view text);
std::vector<std::string_view> directive_words(std::string_view body, Language language);
std::string ascii_lower(std::string_view text);
bool parse_include_directive(std::string_view raw, Language language, std::string& header, bool& angled);
std::string normalize_directive(std::string_view raw, PreprocessorIndent pp_indent);
std::string_view comment_ending(std::string_view bytes);
unsigned line_breaks(std::string_view bytes);
std::string_view range_enter_prefix(std::string_view bytes);
std::string_view range_exit_suffix(std::string_view bytes);
std::string_view part_text(const std::vector<Part>& parts, std::size_t index);
std::string_view part_gap(std::string_view source, const std::vector<Part>& parts, std::size_t index);
bool preserve_part_gap(
    std::string_view source,
    const std::vector<Part>& parts,
    const Settings& settings,
    std::size_t i
);
std::size_t previous_code(const std::vector<Part>& parts, std::size_t index);
std::size_t next_code(const std::vector<Part>& parts, std::size_t index);
std::size_t control_head(const std::vector<Part>& parts, Language language, std::size_t close_paren);
bool span_safe(const std::vector<Part>& parts, std::size_t first, std::size_t last);
std::size_t angle_opener(const std::vector<Part>& parts, std::size_t close);
bool qualified_type(const std::vector<Part>& parts, std::size_t index);
unsigned scope_indent(const Settings& settings, const Part& part);
std::size_t indent_width(const Settings& settings, const Part& part);
bool all_in_range(const std::vector<Part>& parts, std::size_t first, std::size_t last);
bool is_line_marker(std::string_view source, const Part& part);
bool would_join(Language language, const Part& left, const Part& right);
std::string format_directive(const Settings& settings, const Part& part);
void append_indent(std::string& output, const Settings& settings, std::size_t columns);
std::vector<Token> lex_non_whitespace(std::string_view bytes, Language language);
void explain_at(const LayoutContext& ctx, std::size_t offset, std::string_view rule, std::string_view setting);
}
