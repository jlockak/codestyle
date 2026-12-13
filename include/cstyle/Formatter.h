#pragma once

#include <cstddef>
#include <string>
#include <string_view>
#include <vector>

namespace cstyle
{
enum class Language
{
    c, cpp
};

struct Diagnostic
{
    std::size_t offset;
    std::size_t line;
    std::size_t column;
    std::string message;
};

enum class Wrap
{
    legacy, when_needed, always
};

enum class PreprocessorIndent
{
    preserve, none, after_hash, before_hash, code
};

enum class PointerAlign
{
    type, name, middle
};

enum class ColonPlacement
{
    after, before
};

enum class IncludeSort
{
    preserve, blocks
};

struct Settings
{
    unsigned indent_size = 4;
    unsigned max_line_length = 120;
    unsigned continuation = 4;
    unsigned between_functions = 1;
    unsigned between_types = 1;
    unsigned max_consecutive = 1;
    bool use_tabs = false;
    bool crlf = false;
    bool final_newline = true;
    bool break_functions = true;
    bool break_types = true;
    bool break_namespaces = true;
    bool break_lambdas = false;
    bool break_initializers = false;
    bool indent_namespaces = false;
    bool indent_access = false;
    bool indent_cases = true;
    bool indent_case_contents = true;
    bool break_controls = true;
    bool space_binary = true;
    bool space_after_comma = true;
    bool space_before_control = true;
    bool space_before_function = false;
    bool space_inside_parentheses = false;
    bool space_inside_brackets = false;
    bool space_inside_angles = false;
    bool space_inside_braced_initializers = false;
    bool space_after_cast = false;
    bool space_after_unary_operators = false;
    bool space_after_template_keyword = true;
    bool space_before_template_brackets = false;
    bool space_before_inheritance_colon = true;
    PointerAlign pointer_alignment = PointerAlign::type;
    PointerAlign reference_alignment = PointerAlign::type;
    Wrap template_parameters = Wrap::legacy;
    Wrap template_arguments = Wrap::legacy;
    Wrap function_parameters = Wrap::legacy;
    Wrap call_arguments = Wrap::legacy;
    Wrap constructor_initializers = Wrap::legacy;
    ColonPlacement constructor_initializer_colon = ColonPlacement::after;
    Wrap base_classes = Wrap::legacy;
    Wrap braced_initializers = Wrap::legacy;
    bool enum_members_one_per_line = false;
    bool closing_delimiters_own_line = true;
    bool else_own_line = true;
    bool catch_own_line = true;
    Wrap boolean_operators = Wrap::legacy;
    Wrap ternary_operators = Wrap::legacy;
    Wrap call_chains = Wrap::legacy;
    bool compact_empty_functions = false;
    bool compact_single_statement_functions = false;
    bool compact_empty_lambdas = false;
    bool compact_single_statement_lambdas = false;
    bool insert_control_braces = false;
    bool align_assignments = false;
    bool align_declarations = false;
    bool align_trailing_comments = false;
    unsigned function_parameters_max_inline = 0;
    unsigned call_arguments_max_inline = 0;
    PreprocessorIndent preprocessor_indent = PreprocessorIndent::preserve;
    unsigned preprocessor_indent_size = 2;
    bool reflow_comments = false;
    bool join_comment_paragraphs = false;
    IncludeSort sort_includes = IncludeSort::preserve;
    bool group_includes_angled = true;
};

struct Explanation
{
    std::size_t line = 0;
    std::size_t column = 0;
    std::string rule;
    std::string setting;
};

struct Result
{
    std::string bytes;
    std::vector<Diagnostic> diagnostics;
    std::vector<Explanation> explanations;
    bool safe() const
    {
        return diagnostics.empty();
    }
};

struct LineRange
{
    std::size_t start = 0;
    std::size_t end = 0;
};

struct ByteRange
{
    std::size_t offset = 0;
    std::size_t length = 0;
};
Result format(std::string_view source, Language language, const Settings& settings = {});
Result format(
    std::string_view source,
    Language language,
    const Settings& settings,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges = {}
);
Result format(
    std::string_view source,
    Language language,
    const Settings& settings,
    const std::vector<LineRange>& line_ranges,
    const std::vector<ByteRange>& byte_ranges,
    bool explain
);
Result round_trip(std::string_view source, Language language);
}
