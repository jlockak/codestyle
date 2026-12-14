#pragma once

#include "core/model/LayoutModel.h"

#include <string_view>

namespace cstyle::detail
{
bool validates_output(const LayoutContext& ctx, std::string_view output);
}
