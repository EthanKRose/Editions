#include "app/selection_ends.h"

#include <algorithm>

namespace de {

std::pair<Position, Position> endsOf(const Leaves& leaves, const Selection& selection) {
    const auto& [anchor, head] = selection;
    const auto first = std::ranges::find_if(
        leaves.all, [&](const Leaf& leaf) { return leaf.id() == anchor.block || leaf.id() == head.block; });
    const bool isForwards = anchor.block == head.block
                                ? anchor.offset <= head.offset
                                : first == leaves.all.end() || first->id() == anchor.block;
    return isForwards ? std::pair(anchor, head) : std::pair(head, anchor);
}

} // namespace de
