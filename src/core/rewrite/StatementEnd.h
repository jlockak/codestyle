#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>
#include <vector>

namespace cstyle::detail
{
bool block_unexcluded(const std::vector<Part>& parts, std::size_t first, std::size_t last);
std::size_t find_statement_end(
    const std::vector<Part>& parts,
    Language language,
    std::size_t pos,
    std::size_t expected_parent,
    unsigned depth = 0
);
}
