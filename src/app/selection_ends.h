#pragma once

#include "core/edit/editor.h"
#include "layout/layout_state.h"
#include "layout/leaves.h"

#include <utility>

namespace de {

// The ends of a selection in the order of the text. Leaves has all paragraphs of the body.
std::pair<Position, Position> endsOf(const Leaves& leaves, const Selection& selection);

// The footnote with this block, or null.
Ref<Story> noteAround(const Document& document, BlockId block);

// The leaves of the story with this block: of the body, or of a header, footer or note. Of the body if it is
// in none of these. Those of a state are of its document.
Leaves leavesAround(const Document& document, BlockId block);
Ref<Leaves> leavesAround(const LayoutState& state, BlockId block);

} // namespace de
