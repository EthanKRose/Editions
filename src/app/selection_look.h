#pragma once

#include "core/edit/editor.h"
#include "core/model/properties.h"
#include "layout/leaves.h"

#include <utility>

namespace de {

// The ends of a selection in the order of the text. Leaves has all paragraphs of the body.
std::pair<Position, Position> endsOf(const Leaves& leaves, const Selection& selection);

// Which formatting the menus show as switched on. A plain value.
struct SelectionLook {
    bool bold = false, italic = false, underline = false; // all of the selected text, or what is typed next
    Alignment alignment = Alignment::Start;               // of the first selected paragraph
    bool isRightToLeft = false;                           // the same one
};

// Reads the document only. `leaves` are those of the document of the context.
SelectionLook lookOf(const EditContext& context, const Leaves& leaves);

} // namespace de
