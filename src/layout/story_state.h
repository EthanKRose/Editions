#pragma once

#include "layout/layout_state.h"

namespace de {

// A story as a document of its own, with the lists and fields of the whole one, for TableFlow: it has no
// pages. `leaves` are those of the story.
LayoutState storyState(const LayoutState& whole, const Ref<Leaves>& leaves);

} // namespace de
