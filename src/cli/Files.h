#pragma once

#include <filesystem>
#include <iosfwd>
#include <string>
#include <string_view>

namespace cstyle::cli
{
namespace fs = std::filesystem;
std::string read(std::istream& input);
std::string read(const fs::path& path);
bool symlink_in_path(const fs::path& path);
void replace(const fs::path& path, std::string_view original, std::string_view formatted, fs::file_time_type timestamp);
void diff(std::ostream& out, std::string_view label, std::string_view before, std::string_view after);
}
