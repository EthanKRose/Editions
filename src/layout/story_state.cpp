#include "layout/story_state.h"

namespace de {

// Of the page numbers it takes only its own: there can be as many as pages.
LayoutState storyState(const LayoutState& whole, const Ref<Leaves>& leaves) {
    LayoutState result;
    result.document = whole.document;
    result.derived.labels = whole.derived.labels;
    result.derived.fields = whole.derived.fields;
    const auto takeOf = [](BlockId id, auto& to, const auto& all) {
        for (auto each = all.lower_bound({id, 0}); each != all.end() && each->first.first == id; ++each)
            to.insert(*each);
    };
    for (const Leaf& leaf : leaves->all)
        if (leaf.hasFields) {
            takeOf(leaf.id(), result.derived.pageValues, whole.derived.pageValues);
            takeOf(leaf.id(), result.derived.extraWidths, whole.derived.extraWidths);
        }
    result.leaves = leaves;
    result.columns.resize(leaves->tables.size());
    return result;
}

} // namespace de
