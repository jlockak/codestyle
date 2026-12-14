#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>
#include <string>
#include <utility>
#include <vector>

namespace cstyle::detail
{
struct BraceInsertionPlan
{
    std::string rewritten;
    std::vector<bool> in_range;
    std::vector<std::pair<std::size_t, std::size_t>> explain_insertions;
    std::vector<bool> inserted_is_open;
};
bool prepare_brace_insertions(const LayoutContext& ctx, BraceInsertionPlan& plan);
}
