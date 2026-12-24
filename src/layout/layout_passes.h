#pragma once

#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/page_builder.h"

#include <cstddef>
#include <memory>
#include <optional>

namespace de {

// Lays out a document again until its page numbers are those of its pages (docs/SPEC.md 7.8). A second result
// can be as right as the one that this finds: which one it is depends on the numbers at the start.
//
// It ends after five passes at the latest. From the third on, a number that changes takes at least as much
// room as before, so that two results do not take turns. What still changes after the last pass is shown in
// the room of the old number, so that all lines stay where they are.
//
// Use it on the thread of the cache, which must outlive it.
class LayoutPasses {
public:
    static constexpr std::size_t most = 5;

    // The first pass is the complete layout `first`.
    LayoutPasses(LayoutState first, FlowCache& cache);

    // Whether the numbers are right, or no more is done for them.
    bool isDone() const { return !next_; }
    // Lays out one more leaf, as LayoutJob does. False when all is done.
    bool step();
    // The result of the last pass that is complete. Any one is a base for the next version.
    const LayoutState& state() const { return state_; }
    std::size_t count() const { return count_; }

private:
    void look(); // at the pages of state_: what they say goes to next_

    FlowCache& cache_;
    LayoutState state_;
    std::size_t count_ = 1;
    bool isCorrected_ = false;        // the text of the last numbers is in the room of those before
    std::optional<DerivedData> next_; // what to lay out with now
    std::unique_ptr<LayoutJob> job_;
};

} // namespace de
