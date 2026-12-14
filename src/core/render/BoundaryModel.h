#pragma once

#include "core/model/LayoutModel.h"

#include <cstddef>
#include <vector>

namespace cstyle::detail
{
struct Boundary
{
    unsigned lines = 0;
    bool space = false;
    bool preserve = false;
    bool comment_line = false;
};

struct Flat
{
    std::vector<Boundary> boundary;
    std::vector<std::size_t> before;
    std::vector<std::size_t> after;
    std::vector<std::size_t> line_end;
    std::vector<std::size_t> hard_end;
    std::vector<std::size_t> next_operator;
};
Flat flat_layout(const LayoutContext& ctx);
}
