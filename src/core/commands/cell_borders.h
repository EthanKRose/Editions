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

// As layout shows them (core/style/shown_border.h): of the borders on both sides of a line the one that wins.
// Empty where they differ along the line, and where there is no such line. All without a table.
AreaBorders bordersOf(const EditContext& context);

// Gives the lines that have a value here this border, also one of the style None. The cells on both sides of
// a line say the same afterwards. But a cell has one border for all of a side. One that goes on beside the
// touched cells is left alone if the border of the touched cell wins against its own; if not, it gets the new
// one, and so the line changes beside the touched cells too. One step at most, and the selection stays. With
// tracking on the old properties are recorded (SPEC 6.4).
Transaction applyBorders(const EditContext& context, const AreaBorders& borders);

// Changes the borders that show at these lines one by one, for lines that differ along the way. `change` gets
// the line that a border is at and the border, and gives the new one, or nothing to keep it. Where nothing
// shows, nothing comes. A cell with different borders along one side gets the one that wins against none of
// them. Some wishes no borders of cells can show, such as none on one half of a side and the line of the
// table on the other, if None is what the cell itself has. Then as few as possible of the touched borders get
// a style or color that nobody has asked for, and then as few as possible are not as they should be. The rest
// is as for applyBorders(). A hostile table takes time: 3 s for 51,250 cells whose borders all differ.
Transaction changeBorders(const EditContext& context,
                          const std::function<std::optional<Border>(std::optional<Border> AreaBorders::* line,
                                                                    const Border& now)>& change);

} // namespace de
