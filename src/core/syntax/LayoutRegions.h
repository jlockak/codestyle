#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>

namespace cstyle::detail
{
void register_list(LayoutContext& ctx, ListKind kind, std::size_t i, std::size_t close);
void mark_header_lists(LayoutContext& ctx);
void mark_compact_bodies(LayoutContext& ctx);
void mark_ternaries(LayoutContext& ctx);
}
