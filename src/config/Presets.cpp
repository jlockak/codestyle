#include "config/Config.h"

#include <array>

namespace cstyle::config
{
namespace
{
using namespace std::literals;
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
Settings make_kr_preset()
{
    Settings s;
    s.max_line_length = 100;
    s.break_controls = false;
    s.pointer_alignment = PointerAlign::name;
    return s;
}

Settings make_compact_preset()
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
}

Settings make_stroustrup_preset()
{
    Settings s;
    s.max_line_length = 80;
    s.break_types = false;
    s.break_namespaces = false;
    s.break_controls = false;
    s.indent_cases = false;
    return s;
}

Settings make_gnu_preset()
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
}

Settings make_linux_preset()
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
}

Settings make_google_preset()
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
}

Settings make_llvm_preset()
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
}

Settings make_microsoft_preset()
{
    Settings s;
    s.indent_cases = false;
    return s;
}

Settings make_webkit_preset()
{
    Settings s;
    s.break_types = false;
    s.break_namespaces = false;
    s.break_controls = false;
    s.else_own_line = false;
    s.catch_own_line = false;
    s.indent_cases = false;
    return s;
}

Settings make_jsf_preset()
{
    Settings s;
    s.break_lambdas = true;
    s.insert_control_braces = true;
    return s;
}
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
    static constexpr std::array presets = {Preset{"allman", +[]{return Settings{};
    }}, Preset{"kr", &make_kr_preset}, Preset{"compact", &make_compact_preset}, Preset{
        "stroustrup",
        &make_stroustrup_preset
    }, Preset{"gnu", &make_gnu_preset}, Preset{"linux", &make_linux_preset}, Preset{"google", &make_google_preset}, Preset{
        "llvm",
        &make_llvm_preset
    }, Preset{"microsoft", &make_microsoft_preset}, Preset{"webkit", &make_webkit_preset}, Preset{
        "jsf",
        &make_jsf_preset
    },};
    for (const auto& entry : presets)
    {
        if (entry.name == name)
        {
            return entry.build();
        }
    }
    return {};
}
}
