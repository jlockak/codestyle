#pragma once

#include "cstyle/Formatter.h"

#include <optional>
#include <span>

namespace cstyle::config
{
bool parse(std::string_view source, Settings& settings, std::string& error);
std::optional<Settings> preset(std::string_view name);
std::span<const std::string_view> styles();
std::string generate(const Settings& settings = {});
}
