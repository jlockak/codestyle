#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>
#include <string_view>

namespace cstyle::detail
{
struct ExplainGapContext
{
    std::size_t index = 0;
    bool wrapped_boundary = false;
    const List* wrapped_group = nullptr;
    bool wrapped_close = false;
    bool colon_before = false;
    bool expr_break = false;
    unsigned lines = 0;
    bool space = false;
    std::string_view emitted;
};
void explain_gap_edit(const LayoutContext& ctx, const ExplainGapContext& gap_ctx);
}
