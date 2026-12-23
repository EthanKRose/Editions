#pragma once

#include "layout/layout_state.h"

#include <cstddef>

namespace de {

// How many leaves at the front and at the back of a document are the same in both versions, for all that
// pages show of them. No leaf is in both counts.
struct Unchanged {
    std::size_t front = 0, back = 0;
};

// Compares the leaves of two versions of a document. Only `document`, `derived` and `leaves` of the states
// count.
Unchanged unchangedLeaves(const LayoutState& before, const LayoutState& after);

} // namespace de
