#pragma once

#include "core/commands/table_grid.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"
#include "layout/layout_state.h"

#include <cstdint>
#include <vector>

namespace de {

// A row with the resolved properties of what is in it.
struct RowLook {
    RowProps props;
    std::vector<CellProps> cells;
    std::vector<Place> places;
};

// The rows of a table that meet at a line across it, each with its look; no row above the first line and
// below the last one. `columns` as tableColumns() gives them.
struct RowPair {
    const Row* above = nullptr;
    const RowLook* aboveLook = nullptr;
    const Row* below = nullptr;
    const RowLook* belowLook = nullptr;
    bool isApart = false; // these are not neighbours in the table: no cell goes on from one into the other
};

// Whether a cell shows as a part of the one above it. Only if there is one in the same columns.
bool isMergedUp(const RowPair& rows, std::size_t cellBelow);

// Which border shows where cells meet, or a cell and the edge of the table (ECMA-376, part 1, 17.4.66):
// - That of a cell beats that of the table, also if it says that there is none.
// - Else a border beats none, then the one with the higher weight: the number of its lines times the place of
//   its style in the list of the standard. If both weigh the same, the style that comes first in the list.
// - The standard says nothing of the width, which counts next. Then the darker one, and at last that of the
// cell that comes first. In what a table style gives to a part of a table, the line between two columns is
// `borderInsideV`, if it has one.
//
// The lines between two rows from left to right, with their tops at 0, and the lines in a row, as high as
// `height`, from 0 on. Those of merged cells are left out.
std::vector<TableLine> linesAcross(const TableProps& table, const RowPair& rows,
                                   const std::vector<Emu>& columns);
std::vector<TableLine> linesDown(const TableProps& table, const Row& row, const RowLook& look,
                                 const std::vector<Emu>& columns, Emu height);

} // namespace de
