#pragma once

#include "core/model/LayoutModel.h"

#include <string_view>

namespace cstyle::detail
{
std::string_view annotate_syntax(LayoutContext & ctx);
}
