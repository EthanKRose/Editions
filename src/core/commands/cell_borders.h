#pragma once

#include "core/edit/editor.h"
#include "core/model/properties.h"

#include <optional>

namespace de {

// The lines around the touched cells as one block (touchedArea() in tables.h), and those between them.
struct AreaBorders {
    std::optional<Border> top, bottom, start, end, insideH, insideV;
};

// As they show, from the cells and the table. Empty where they differ, and where there is no such line. All
// without a table.
AreaBorders bordersOf(const EditContext& context);

// Gives the lines that have a value here this border, also one of the style None. The cells on both sides of
// a line say the same afterwards, so that none of them wins over the other. One step at most, and the
// selection stays. With tracking on the old properties are recorded (SPEC 6.4).
Transaction applyBorders(const EditContext& context, const AreaBorders& borders);

} // namespace de
