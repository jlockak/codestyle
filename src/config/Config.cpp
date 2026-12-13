#include "Config.h"

#include <array>
#include <charconv>
#include <set>
#include <variant>

namespace cstyle::config
{
namespace
{
using Field = std::variant<unsigned Settings::*, bool Settings::*, Wrap Settings::*, PreprocessorIndent Settings::*, PointerAlign Settings::*, ColonPlacement Settings::*, IncludeSort Settings::*>;
struct Entry
{
    std::string_view section;
    std::string_view key;
    Field field;
    std::string_view yes = "true";
    std::string_view no = "false";
    unsigned minimum = 1;
    unsigned maximum = 16;
};
constexpr std::array schema = {
    Entry{"general", "indent_size", &Settings::indent_size},
    Entry{"general", "use_tabs", &Settings::use_tabs},
    Entry{"general", "max_line_length", &Settings::max_line_length, "", "", 1, 10000},
    Entry{"general", "line_endings", &Settings::crlf, "crlf", "lf"},
    Entry{"general", "final_newline", &Settings::final_newline},
    Entry{"braces", "functions", &Settings::break_functions, "break", "attach"},
    Entry{"braces", "types", &Settings::break_types, "break", "attach"},
    Entry{"braces", "namespaces", &Settings::break_namespaces, "break", "attach"},
    Entry{"braces", "control_blocks", &Settings::break_controls, "break", "attach"},
    Entry{"braces", "lambdas", &Settings::break_lambdas, "break", "attach"},
    Entry{"braces", "initializers", &Settings::break_initializers, "break", "attach"},
    Entry{"braces", "else", &Settings::else_own_line, "own_line", "attach"},
    Entry{"braces", "catch", &Settings::catch_own_line, "own_line", "attach"},
    Entry{"braces", "compact_empty_functions", &Settings::compact_empty_functions},
    Entry{"braces", "compact_single_statement_functions", &Settings::compact_single_statement_functions},
    Entry{"braces", "compact_empty_lambdas", &Settings::compact_empty_lambdas},
    Entry{"braces", "compact_single_statement_lambdas", &Settings::compact_single_statement_lambdas},
    Entry{"braces", "insert_control_braces", &Settings::insert_control_braces},
    Entry{"indentation", "namespaces", &Settings::indent_namespaces},
    Entry{"indentation", "access_modifiers", &Settings::indent_access},
    Entry{"indentation", "switch_cases", &Settings::indent_cases},
    Entry{"indentation", "case_contents", &Settings::indent_case_contents},
    Entry{"indentation", "continuation", &Settings::continuation, "", "", 1, 64},
    Entry{"spacing", "around_binary_operators", &Settings::space_binary},
    Entry{"spacing", "after_comma", &Settings::space_after_comma},
    Entry{"spacing", "before_control_parentheses", &Settings::space_before_control},
    Entry{"spacing", "before_function_parentheses", &Settings::space_before_function},
    Entry{"spacing", "inside_parentheses", &Settings::space_inside_parentheses},
    Entry{"spacing", "inside_brackets", &Settings::space_inside_brackets},
    Entry{"spacing", "inside_angles", &Settings::space_inside_angles},
    Entry{"spacing", "inside_braced_initializers", &Settings::space_inside_braced_initializers},
    Entry{"spacing", "after_cast", &Settings::space_after_cast},
    Entry{"spacing", "after_unary_operators", &Settings::space_after_unary_operators},
    Entry{"spacing", "after_template_keyword", &Settings::space_after_template_keyword},
    Entry{"spacing", "before_template_brackets", &Settings::space_before_template_brackets},
    Entry{"spacing", "before_inheritance_colon", &Settings::space_before_inheritance_colon},
    Entry{"declarations", "pointer_alignment", &Settings::pointer_alignment},
    Entry{"declarations", "reference_alignment", &Settings::reference_alignment},
    Entry{"blank_lines", "between_functions", &Settings::between_functions, "", "", 0, 16},
    Entry{"blank_lines", "between_types", &Settings::between_types, "", "", 0, 16},
    Entry{"blank_lines", "max_consecutive", &Settings::max_consecutive, "", "", 0, 16},
    Entry{"wrapping", "template_parameters", &Settings::template_parameters},
    Entry{"wrapping", "template_arguments", &Settings::template_arguments},
    Entry{"wrapping", "function_parameters", &Settings::function_parameters},
    Entry{"wrapping", "call_arguments", &Settings::call_arguments},
    Entry{"wrapping", "constructor_initializers", &Settings::constructor_initializers},
    Entry{"wrapping", "constructor_initializer_colon", &Settings::constructor_initializer_colon},
    Entry{"wrapping", "base_classes", &Settings::base_classes},
    Entry{"wrapping", "closing_delimiters", &Settings::closing_delimiters_own_line, "own_line", "attach"},
    Entry{"wrapping", "boolean_operators", &Settings::boolean_operators},
    Entry{"wrapping", "ternary_operators", &Settings::ternary_operators},
    Entry{"wrapping", "call_chains", &Settings::call_chains},
    Entry{"wrapping", "braced_initializers", &Settings::braced_initializers},
    Entry{"wrapping", "enum_members_one_per_line", &Settings::enum_members_one_per_line},
    Entry{"wrapping", "function_parameters_max_inline", &Settings::function_parameters_max_inline, "", "", 0, 10000},
    Entry{"wrapping", "call_arguments_max_inline", &Settings::call_arguments_max_inline, "", "", 0, 10000},
    Entry{"alignment", "assignments", &Settings::align_assignments},
    Entry{"alignment", "declarations", &Settings::align_declarations},
    Entry{"alignment", "trailing_comments", &Settings::align_trailing_comments},
    Entry{"preprocessor", "indent", &Settings::preprocessor_indent},
    Entry{"preprocessor", "indent_size", &Settings::preprocessor_indent_size},
    Entry{"comments", "reflow", &Settings::reflow_comments},
    Entry{"comments", "join_paragraphs", &Settings::join_comment_paragraphs},
    Entry{"includes", "sort", &Settings::sort_includes},
    Entry{"includes", "group_angled", &Settings::group_includes_angled}
};
using namespace std::literals;
constexpr std::array wrap_names = {"legacy"sv, "when_needed"sv, "always"sv};
constexpr std::array preprocessor_indent_names = {"preserve"sv, "none"sv, "after_hash"sv, "before_hash"sv, "code"sv};
constexpr std::array pointer_align_names = {"type"sv, "name"sv, "middle"sv};
constexpr std::array colon_placement_names = {"after"sv, "before"sv};
constexpr std::array include_sort_names = {"preserve"sv, "blocks"sv};
constexpr std::array style_names = {
    "allman"sv,
    "kr"sv,
    "compact"sv,
    "stroustrup"sv,
    "gnu"sv,
    "linux"sv,
    "google"sv,
    "llvm"sv,
    "microsoft"sv,
    "webkit"sv,
    "jsf"sv
};
std::string_view trim(std::string_view value)
{
    const auto first = value.find_first_not_of(" \t\r");
    if (first == value.npos)
    {
        return {};
    }
    return value.substr(first, value.find_last_not_of(" \t\r") - first + 1);
}

template <class Enum, std::size_t N>
bool set_enum(std::string_view value, const std::array<std::string_view, N>& names, Enum& target)
{
    for (std::size_t i = 0; i < names.size(); ++i)
    {
        if (value == names[i])
        {
            target = static_cast<Enum>(i);
            return true;
        }
    }
    return false;
}

bool set(const Entry& entry, std::string_view value, Settings& target)
{
    if (const auto flag = std::get_if<bool Settings::*>(& entry.field))
    {
        if (value != entry.yes && value != entry.no)
        {
            return false;
        }
        target.**flag = value == entry.yes;
        return true;
    }
    if (const auto wrap = std::get_if<Wrap Settings::*>(&entry.field))
    {
        return set_enum(value, wrap_names, target.**wrap);
    }
    if (const auto pp = std::get_if<PreprocessorIndent Settings::*>(&entry.field))
    {
        return set_enum(value, preprocessor_indent_names, target.**pp);
    }
    if (const auto pa = std::get_if<PointerAlign Settings::*>(&entry.field))
    {
        return set_enum(value, pointer_align_names, target.**pa);
    }
    if (const auto cp = std::get_if<ColonPlacement Settings::*>(&entry.field))
    {
        return set_enum(value, colon_placement_names, target.**cp);
    }
    if (const auto inc = std::get_if<IncludeSort Settings::*>(&entry.field))
    {
        return set_enum(value, include_sort_names, target.**inc);
    }
    unsigned number = 0;
    const auto end = value.data() + value.size();
    const auto parsed = std::from_chars(value.data(), end, number);
    if (parsed.ec != std::errc{} || parsed.ptr != end || number < entry.minimum || number > entry.maximum)
    {
        return false;
    }
    target.*std::get<unsigned Settings::*>(entry.field) = number;
    return true;
}
}
bool parse(std::string_view source, Settings& settings, std::string& error)
{
    struct Assignment
    {
        const Entry* entry;
        std::string_view value;
        std::size_t line;
    };
    std::optional<Settings> base;
    std::vector<Assignment> assignments;
    std::string_view section;
    std::set<std::string_view> sections;
    std::set<const Entry*> seen;
    std::size_t line = 0;
    if (source.starts_with("\xef\xbb\xbf"))
    {
        source.remove_prefix(3);
    }
    while (!source.empty())
    {
        ++line;
        const auto end = source.find('\n');
        const auto text = trim(source.substr(0, end));
        source = end == source.npos ? std::string_view{} : source.substr(end + 1);
        if (text.empty() || text.starts_with('#') || text.starts_with(';'))
        {
            continue;
        }
        const auto fail = [&](std::string_view message)
        {
            error = std::to_string(line) + ": " + std::string(message);
            return false;
        };
        if (text.starts_with('[') && text.ends_with(']'))
        {
            section = trim(text.substr(1, text.size() - 2));
            bool known = false;
            for (const auto& entry : schema)
            {
                known |= entry.section == section;
            }
            if (!known)
            {
                return fail("unknown section");
            }
            if (!sections.insert(section).second)
            {
                return fail("duplicate section");
            }
            continue;
        }
        const auto equal = text.find('=');
        if (equal == text.npos)
        {
            return fail("expected a setting assignment");
        }
        const auto key = trim(text.substr(0, equal));
        const auto value = trim(text.substr(equal + 1));
        if (section == "general" && key == "based_on")
        {
            if (base)
            {
                return fail("duplicate setting");
            }
            base = preset(value);
            if (!base)
            {
                return fail("unknown base style");
            }
            continue;
        }
        const Entry* match = nullptr;
        for (const auto& entry : schema)
        {
            if (entry.section == section && entry.key == key)
            {
                match = &entry;
            }
        }
        if (!match)
        {
            return fail("unknown setting");
        }
        if (!seen.insert(match).second)
        {
            return fail("duplicate setting");
        }
        assignments.push_back({match, value, line});
    }
    auto parsed = base.value_or(Settings{});
    for (const auto& assignment : assignments)
    {
        if (assignment.value.empty() || !set(*assignment.entry, assignment.value, parsed))
        {
            error = std::to_string(assignment.line) + ": invalid setting value";
            return false;
        }
    }
    settings = parsed;
    return true;
}

std::span<const std::string_view> styles()
{
    return style_names;
}

std::optional<Settings> preset(std::string_view name)
{
    struct Preset
    {
        std::string_view name;
        Settings(*build)();
    };
    static constexpr std::array presets = {Preset{"allman", []
    {
        return Settings{};
    }}, Preset{"kr", []
    {
        Settings s;
        s.max_line_length = 100;
        s.break_controls = false;
        s.pointer_alignment = PointerAlign::name;
        return s;
    }}, Preset{"compact", []
    {
        Settings s;
        s.indent_size = 2;
        s.continuation = 2;
        s.max_line_length = 100;
        s.break_functions = false;
        s.break_namespaces = false;
        s.break_types = false;
        s.break_controls = false;
        return s;
    }}, Preset{"stroustrup", []
    {
        Settings s;
        s.max_line_length = 80;
        s.break_types = false;
        s.break_namespaces = false;
        s.break_controls = false;
        s.indent_cases = false;
        return s;
    }}, Preset{"gnu", []
    {
        Settings s;
        s.indent_size = 2;
        s.continuation = 2;
        s.max_line_length = 79;
        s.indent_cases = false;
        s.space_before_function = true;
        s.pointer_alignment = PointerAlign::name;
        s.reference_alignment = PointerAlign::name;
        return s;
    }}, Preset{"linux", []
    {
        Settings s;
        s.indent_size = 8;
        s.use_tabs = true;
        s.continuation = 8;
        s.max_line_length = 80;
        s.break_types = false;
        s.break_namespaces = false;
        s.break_controls = false;
        s.else_own_line = false;
        s.catch_own_line = false;
        s.indent_cases = false;
        s.pointer_alignment = PointerAlign::name;
        s.reference_alignment = PointerAlign::name;
        return s;
    }}, Preset{"google", []
    {
        Settings s;
        s.indent_size = 2;
        s.continuation = 4;
        s.max_line_length = 80;
        s.break_functions = false;
        s.break_types = false;
        s.break_namespaces = false;
        s.break_controls = false;
        s.else_own_line = false;
        s.catch_own_line = false;
        s.compact_empty_functions = true;
        s.compact_empty_lambdas = true;
        return s;
    }}, Preset{"llvm", []
    {
        Settings s;
        s.indent_size = 2;
        s.continuation = 2;
        s.max_line_length = 80;
        s.break_functions = false;
        s.break_types = false;
        s.break_namespaces = false;
        s.break_controls = false;
        s.else_own_line = false;
        s.catch_own_line = false;
        s.indent_cases = false;
        s.pointer_alignment = PointerAlign::name;
        s.reference_alignment = PointerAlign::name;
        return s;
    }}, Preset{"microsoft", []
    {
        Settings s;
        s.indent_cases = false;
        return s;
    }}, Preset{"webkit", []
    {
        Settings s;
        s.break_types = false;
        s.break_namespaces = false;
        s.break_controls = false;
        s.else_own_line = false;
        s.catch_own_line = false;
        s.indent_cases = false;
        return s;
    }}, Preset{"jsf", []
    {
        Settings s;
        s.break_lambdas = true;
        s.insert_control_braces = true;
        return s;
    }}};
    for (const auto& entry : presets)
    {
        if (entry.name == name)
        {
            return entry.build();
        }
    }
    return {};
}

std::string generate(const Settings& settings)
{
    std::string result;
    std::string_view section;
    for (const auto& entry : schema)
    {
        if (section != entry.section)
        {
            if (!result.empty())
            {
                result += '\n';
            }
            section = entry.section;
            result += '[';
            result += section;
            result += "]\n";
        }
        result += entry.key;
        result += " = ";
        if (const auto flag = std::get_if<bool Settings::*>(& entry.field))
        {
            result += settings.**flag ? entry.yes : entry.no;
        }
        else if (const auto wrap = std::get_if<Wrap Settings::*>(&entry.field))
        {
            result += wrap_names[static_cast<std::size_t>(settings.**wrap)];
        }
        else if (const auto pp = std::get_if<PreprocessorIndent Settings::*>(&entry.field))
        {
            result += preprocessor_indent_names[static_cast<std::size_t>(settings.**pp)];
        }
        else if (const auto pa = std::get_if<PointerAlign Settings::*>(&entry.field))
        {
            result += pointer_align_names[static_cast<std::size_t>(settings.**pa)];
        }
        else if (const auto cp = std::get_if<ColonPlacement Settings::*>(&entry.field))
        {
            result += colon_placement_names[static_cast<std::size_t>(settings.**cp)];
        }
        else if (const auto inc = std::get_if<IncludeSort Settings::*>(&entry.field))
        {
            result += include_sort_names[static_cast<std::size_t>(settings.**inc)];
        }
        else
        {
            result += std::to_string(settings.*std::get<unsigned Settings::*>(entry.field));
        }
        result += '\n';
    }
    return result;
}
}
