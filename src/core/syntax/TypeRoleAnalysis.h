#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>

namespace cstyle::detail
{
void collect_declared_type_names(LayoutContext& ctx);
void mark_roles(LayoutContext& ctx);
void mark_inheritance_colons(LayoutContext& ctx);
std::size_t incomplete_expression(const LayoutContext& ctx);
}
