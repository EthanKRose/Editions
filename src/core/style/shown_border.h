#pragma once

#include "core/base/units.h"
#include "core/model/properties.h"

#include <optional>

namespace de {

// Which border shows where cells meet, or a cell and the edge of the table (ECMA-376, part 1, 17.4.66). For
// layout, and for the commands that change what shows:
// - That of a cell beats that of the table, also if it says that there is none.
// - Else a border beats none, then the one with the higher weight: the number of its lines times the place of
//   its style in the list of the standard. If both weigh the same, the style that comes first in the list.
// - The standard says nothing of the width, which counts next. Then the darker one, and at last that of the
// cell that comes first. In what a table style gives to a part of a table, the line between two columns is
// `borderInsideV`, if it has one.

// How thick each line and each gap of a border is, within what Word takes: a quarter of a point to 12 points.
// Nothing without a style.
Emu lineWidth(const Border& border);
int lineCount(const Border& border);

// Of one of the two sides that meet at a line. No border: there is none, or no cell.
struct BorderSide {
    Border border;
    bool isOfCell = false; // not of the table
};

// The upper or lower side, and the start or end, of a cell with these resolved properties in a table with
// these. `isOuter`: no cell is there. `direct` is what the cell has itself, without the style.
BorderSide sideAcross(const TableProps& table, const CellProps& look, bool isTop, bool isOuter);
BorderSide sideDown(const TableProps& table, const CellProps& direct, const CellProps& look, bool isStart,
                    bool isOuter);

// What shows. `first` is that of the cell above, or before. An empty border if there is none.
Border shownBorder(const BorderSide& first, const BorderSide& second);

} // namespace de
