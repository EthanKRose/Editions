#pragma once

#include "core/edit/editor.h"
#include "core/model/properties.h"

#include <functional>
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

// Changes the borders that show at these lines one by one, for lines that differ along the way. `change` gets
// the line that a border is at and the border, and gives the new one, or nothing to keep it. A border of a
// cell, also from the style, changes on that cell; one of the table comes onto the cells on both sides, where
// none of them has its own. Where nothing shows, nothing comes. All are read before the first is changed. The
// rest is as for applyBorders().
Transaction changeBorders(const EditContext& context,
                          const std::function<std::optional<Border>(std::optional<Border> AreaBorders::* line,
                                                                    const Border& now)>& change);

} // namespace de
