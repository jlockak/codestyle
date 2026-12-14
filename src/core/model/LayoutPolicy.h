#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>
#include <string_view>

namespace cstyle::detail
{
Wrap list_policy(const Settings& settings, ListKind kind);
unsigned max_inline_items(const Settings& settings, ListKind kind);
bool is_fallback_list(const LayoutContext& ctx, std::size_t i);
Wrap expression_policy(const LayoutContext& ctx, std::size_t i);
bool expression_break(const LayoutContext& ctx, std::size_t i);
std::string_view list_setting_name(ListKind kind);
}
