#pragma once

#include "core/edit/editor.h"
#include "layout/leaves.h"

#include <utility>

namespace de {

// The ends of a selection in the order of the text. Leaves has all paragraphs of the body.
std::pair<Position, Position> endsOf(const Leaves& leaves, const Selection& selection);

} // namespace de
