#pragma once

#include "core/base/units.h"
#include "core/commands/table_grid.h"
#include "core/model/properties.h"
#include "layout/line_breaker.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace de {

// What one cell asks of the columns that it spans.
struct CellNeeds {
    Place place;
    std::optional<TableWidth> width;
    ContentWidths content; // with the margins of the cell
};
using RowNeeds = std::vector<CellNeeds>; // one per cell

// The columns of a table: where they begin, and the last one ends, from the left edge of a region of this
// width. In a table from right to left they go to the left. There are as many as the grid has, and at least
// one.
//
// Fixed ones have the widths of the grid. Others fit their content, by these rules:
// - A column asks for the width that its cells ask for, or else for its widest line, and never for less than
//   its longest word. What a cell over several columns asks for more is shared among them by the grid.
// - The table is as wide as it says, or else as its columns ask for, up to the width of the region. Columns
//   that ask for less than that grow in proportion if the table has a width of its own.
// - If there is no room for all, each column gives way in proportion to what it has over its longest word. If
//   there is no room for the words, they are broken: the table stays in the region.
// Without `rows`, the columns are those of the grid too.
std::vector<Emu> tableColumns(const TableProps& table, const std::vector<Emu>& grid,
                              const std::vector<const RowNeeds*>& rows, Emu width);

// What a table in a cell asks of it.
ContentWidths tableNeeds(const TableProps& table, const std::vector<Emu>& grid,
                         const std::vector<const RowNeeds*>& rows);

inline bool isFixed(const TableProps& table) { return table.fixedLayout.value_or(false); }

} // namespace de
