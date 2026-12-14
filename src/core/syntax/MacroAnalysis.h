#pragma once

#include "core/model/LayoutModel.h"

namespace cstyle::detail
{
void collect_macros(LayoutContext& ctx);
void mark_paired_macros(LayoutContext& ctx);
void freeze_macro_invocations(LayoutContext& ctx);
}
