#pragma once

#include "core/base/result.h"
#include "core/base/units.h"
#include "core/commands/props_patch.h"
#include "core/edit/editor.h"
#include "core/model/properties.h"

#include <optional>
#include <vector>

namespace de {

// Formatting of tables, rows and cells (SPEC 5.5), on what touchedArea() gives; without a table they do
// nothing. The selection stays, and each is one step at most. With tracking on the old properties are
// recorded (SPEC 6.4). See text.h for what holds for all commands.

using TablePropsPatch = PropsPatch<TableProps>;
using RowPropsPatch = PropsPatch<RowProps>;
using CellPropsPatch = PropsPatch<CellProps>;

// Changes the table. Its width is not tracked: rejecting changes never touches widths (SPEC 6.5).
Transaction applyTableProps(const EditContext& context, const TablePropsPatch& patch);
// Changes the touched rows, but never the columns they leave empty (gridBefore, gridAfter and their widths).
Transaction applyRowProps(const EditContext& context, const RowPropsPatch& patch);
// Changes every cell that lies in the touched rows and columns, also in part, and those that a merge hides.
// Never the grid: gridSpan, verticalMerge and width stay as they are.
Transaction applyCellProps(const EditContext& context, const CellPropsPatch& patch);

// Gives the columns of the table these widths, from the start side on. Cells and rows that say how wide they
// are follow, and so does the table, whose columns no longer fit their content by themselves. Not tracked.
// Refuses another number of columns than the grid has, and widths that are not positive or beyond any page.
Result<Transaction> setColumnWidths(const EditContext& context, const std::vector<Emu>& widths);

// The least width that leaves room in each column of the grid: the padding of its cells, and some more for
// text. For a UI that lets the user pull at a column.
std::vector<Emu> leastColumnWidths(const Document& document, const Table& table);

// What the selected part of a table looks like, for a dialog. The values are the effective ones, as
// StyleResolver gives them, and empty where the rows or cells differ. A cell's borders and verticalMerge are
// also empty if it has none of its own.
struct TableAreaLook {
    TableProps table;
    RowProps row;
    CellProps cell;
    std::vector<Emu> columns; // the grid
};
// Nothing without a table.
std::optional<TableAreaLook> tableLookOf(const EditContext& context);

} // namespace de
