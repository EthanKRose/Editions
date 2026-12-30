#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"
#include "core/model/document.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <unordered_map>
#include <vector>

namespace de {

// Restores rule 5 of SPEC 4.3: a merged cell without a cell of the same span above it starts its own merge
// and keeps its content, a grid that is too narrow is extended, and a cell that spans nothing spans one
// column. For every command that removes or resizes rows or cells, once at its end, and for importers. The
// caller must have bounded the columns first, spans and gridBefore and gridAfter included
// (DocumentLimits::tableColumns), because the grid gets an entry for each. Returns the same node if nothing
// is wrong.
Ref<Table> repairTable(const Ref<Table>& table);

// The rows that stay when those go for which `isGoing` holds, one flag per row. Where a merge started in one
// of them, its next cell starts it now, and gets what it shows, with its own text behind that if it hid any:
// deleting a row takes no text that others see in the rows that stay.
// Such a cell loses the empty paragraphs that it hid, which are added to `dropped`, each with the place in
// what is shown that stands for it. `isWithText`, if given: rows that go with all text in them.
using DroppedParagraphs = std::unordered_map<BlockId, Position>;
std::vector<Ref<Row>> withoutRows(const std::vector<Ref<Row>>& rows, const std::vector<bool>& isGoing,
                                  DroppedParagraphs& dropped, const std::vector<bool>& isWithText = {});

// What a selection touches of the innermost table that holds both of its ends: the smallest rectangle around
// the two cells with the ends, each with all rows and columns that it covers. Of a vertically merged cell
// these are the rows of the whole merge, also from inside its hidden part. Another cell that reaches out of
// the rectangle does not make it larger: a deletion only cuts it.
struct TableArea {
    Ref<Table> table;
    std::size_t firstRow = 0, endRow = 0;       // from the first up to, not including, the end
    std::size_t firstColumn = 0, endColumn = 0; // of the grid
    bool isOneCell = false; // both ends are in the same cell, or in cells that a merge shows as one

    // How many insertRows() and insertColumns() put in.
    std::size_t newRows() const { return isOneCell ? 1 : endRow - firstRow; }
    std::size_t newColumns() const { return isOneCell ? 1 : endColumn - firstColumn; }
};
// Nothing if no table holds both ends. For the commands below, and for a UI that shows what they will do.
std::optional<TableArea> touchedArea(const Document& document, const Selection& selection);

// The other way round: from the start of the first cell that shows in these rows and columns of the grid to
// the end of the last one, so that touchedArea() gives them, and more if a cell reaches out of them. Of a
// table whose rows do not all have the same columns it can be less. Nothing if no cell is there.
std::optional<Selection> selectionOver(const TableArea& area);

// A selection over several cells of a table means these cells, and all that is in them (SPEC 5.5).
struct SelectedCells {
    TableArea area;
    std::vector<Ref<Cell>> cells; // in reading order; at least two
};
// All cells of touchedArea() that show, also those that only reach into it, as layout draws the selection.
// Nothing if the ends are in one cell, or no table holds both.
std::optional<SelectedCells> selectedCells(const Document& document, const Selection& selection);

// The table commands (SPEC 5.5). With tracking on they mark what they insert or delete as SPEC 6.4 says, and
// the caret of a deletion goes to where it does without. They may throw std::bad_alloc. Those for rows and
// columns work on touchedArea(), do nothing without one, and put newRows() or newColumns() in. Positions are
// those of the grid: gridBefore, gridAfter and spans count.

enum class RowSide : std::uint8_t { Above, Below };
enum class ColumnSide : std::uint8_t { Left, Right }; // as seen, also in a table from right to left

// The most cells that insertTable() makes. A larger number could only be a mistake, and use up the memory.
inline constexpr std::size_t maxNewTableCells = 100'000;

// Deletes the selection and puts a table with visible borders at the caret, which goes into the first cell.
// The table comes before the caret's paragraph, or between its halves if there is text before the caret, or
// if there would be no paragraph between two tables or at the start of a contents list. Its columns are
// equally wide, up to one EMU, and fill the column of text or the cell around it.
//
// Refuses no rows or columns, more than maxNewTableCells or DocumentLimits::tableColumns, deeper nesting than
// DocumentLimits::blockNesting, and a place inside an inline content control.
Result<Transaction> insertTable(const EditContext& context, std::size_t rows, std::size_t columns);

// New rows look like the touched row next to them: its cells, their formatting and that of their last
// paragraphs, but no content or tracking, and no unknown data with an identity of its own. They are header
// rows if the row below them is one. A cell whose merge goes on across the place is continued in them. The
// caret goes into the first new row, in the column where it was, or into the merged cell that covers it
// there.
Transaction insertRows(const EditContext& context, RowSide side);

// Where a merge started in a row that goes and goes on below, its text stays and shows in its next cell, see
// withoutRows(). With tracking it is not marked, and moves when the deletion is accepted. The caret goes into
// the nearest cell left. Without any cell left the table goes, and the caret goes to the next paragraph.
Transaction deleteRows(const EditContext& context);

// In each row, the cell in the touched column next to the new ones decides: one that reaches across the place
// gets wider, otherwise new cells come beside it that look like it, and are not merged. Columns that a row
// leaves empty there (gridBefore, gridAfter) become more. A row that ends before that column stays as it is.
// The table keeps its width: all columns shrink in proportion, and with them the cells that say how wide they
// are. The caret goes into the first new column.
//
// Refuses more columns than DocumentLimits::tableColumns.
Result<Transaction> insertColumns(const EditContext& context, ColumnSide side);

// Cells get narrower by the columns they lose, and go with their last one. So does a row with its last cell.
// The other columns keep their widths, and the table gets narrower. For the caret and a table without cells
// see deleteRows().
Transaction deleteColumns(const EditContext& context);

// The two commands below are not tracked (SPEC 6.4): rejecting other changes later leaves the cells as they
// are now.

// Makes one cell of touchedArea(), which gets as large as it must be to cut no cell. That cell looks like the
// first one, and has the content of all in reading order, but of an empty cell only if all are empty. The
// caret goes to its start.
//
// Refuses less than two cells, rows that do not have cells there, and cells with text whose tracked insertion
// or deletion the first cell does not share: the text would go or stay with that.
Result<Transaction> mergeCells(const EditContext& context);

// Makes so many rows and columns of the cell that holds both ends, also of a merged one: first the rows and
// columns of the table that it covers are used, then new ones are made. Its new columns are equally wide,
// but for up to one point where the table has an edge already. The cells beside and above it keep their size
// and span what is new. All content stays in the first new cell, the others are like it without content.
//
// Refuses several cells, nothing, more than maxNewTableCells or DocumentLimits::tableColumns, and columns
// that would be narrower than a point.
Result<Transaction> splitCell(const EditContext& context, std::size_t rows, std::size_t columns);

} // namespace de
