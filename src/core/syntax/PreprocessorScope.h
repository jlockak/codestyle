#pragma once

#include "core/model/LayoutModel.h"

#include <string_view>
#include <vector>

namespace cstyle::detail
{
struct Branch
{
    std::vector<std::size_t> incoming;
    std::vector<std::size_t> outgoing;
    std::vector<bool> active_cases;
    unsigned depth;
    bool saw_alternative = false;
    bool saw_else = false;
};
void mark_linkage_wrappers(LayoutContext& ctx);
std::string_view handle_off_on_marker(
    LayoutContext
        & ctx,
    std::size_t i,
    std::string_view marker_text,
    std::string_view previous,
    const std::vector<std::size_t>& stack
);
std::string_view handle_directive_token(
    LayoutContext
        & ctx,
    std::size_t i,
    std::vector<Branch>& branches,
    std::vector<std::size_t>& stack,
    unsigned& depth
);
}
