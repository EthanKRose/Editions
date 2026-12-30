#include "app/selection_ends.h"

#include "core/edit/block_path.h"

#include <algorithm>
#include <memory>
#include <optional>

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

namespace {

// Null for one in the body or in none.
Ref<Story> partAround(const Document& document, BlockId block) {
    const std::optional<BlockPath> path = findNode(document, block);
    const bool isOne =
        path && (path->story->kind == StoryKind::Header || path->story->kind == StoryKind::Footer ||
                 path->story->kind == StoryKind::Footnote);
    return isOne ? path->story : nullptr;
}

} // namespace

Ref<Story> noteAround(const Document& document, BlockId block) {
    const std::optional<BlockPath> path = findNode(document, block);
    return path && path->story->kind == StoryKind::Footnote ? path->story : nullptr;
}

Leaves leavesAround(const Document& document, BlockId block) {
    const Ref<Story> story = partAround(document, block);
    return story ? Leaves(*story, document.finalSection) : Leaves(document);
}

Ref<Leaves> leavesAround(const LayoutState& state, BlockId block) {
    const Ref<Story> story = partAround(state.document, block);
    return story ? std::make_shared<const Leaves>(*story, state.document.finalSection) : state.leaves;
}

} // namespace de
