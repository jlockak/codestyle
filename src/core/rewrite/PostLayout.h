#pragma once

#include "core/model/LayoutModel.h"

#include <string>
#include <string_view>

namespace cstyle::detail
{
void align_output(const LayoutContext& ctx, std::string& output);
void sort_includes_output(const LayoutContext& ctx, std::string& output);
void reflow_comment_output(const LayoutContext& ctx, std::string& output);
}
