#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>

namespace cstyle::detail
{
Scope brace_scope(const LayoutContext& ctx, std::size_t i, std::size_t prior);
}
