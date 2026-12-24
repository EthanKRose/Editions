#pragma once

#include "core/base/result.h"
#include "core/commands/draft.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/commands/unknown_xml.h"
#include "core/edit/editor.h"
#include "core/model/ids.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

// Internal to src/core: how commands build the new version of a table from the old one, sharing all rows and
// cells that stay as they are, and make at most two steps of the difference.

namespace de {

// The properties without unknown data that belongs to one place only.
template <class Props> Ref<Props> withoutIdentity(const Ref<Props>& old) {
    if (old->unknown == UnknownProps{})
        return old;
    Props result = *old;
    removeIdentity(result.unknown);
    return std::make_shared<const Props>(std::move(result));
}

// Makes cells that look like others, but are empty, not merged, and untracked unless setMarks() is called.
class CellsLike {
public:
    CellsLike(const Cell& cell, IdSource& ids);

    // For all that make() gives from now on.
    template <class Change> void change(const Change& edit) {
        CellProps props = *cell_.props;
        edit(props);
        cell_.props = std::make_shared<const CellProps>(std::move(props));
    }
    void setShells(std::vector<Ref<OpaqueXml>> shells) { cell_.shells = std::move(shells); }
    void setMarks(Ref<RevisionMarks> marks) { cell_.marks = std::move(marks); }

    Ref<Cell> make();

private:
    IdSource& ids_;
    Cell cell_;
    Paragraph paragraph_;
};

// The content controls that both rows, or both cells, are in: what comes between them is in these too.
template <class Node> std::vector<Ref<OpaqueXml>> commonShells(const Node& a, const Node& b) {
    const auto end = std::ranges::mismatch(a.shells, b.shells).in1;
    return {a.shells.begin(), end};
}

// What happens to the columns of a grid.
struct ColumnChange {
    enum class Kind : std::uint8_t { InsertBefore, InsertAfter, Delete };

    Kind kind;
    std::uint64_t at, count; // the first new or deleted column, and how many there are

    // The touched column beside new ones, which decides what a row does.
    std::uint64_t like() const { return kind == Kind::InsertAfter ? at - 1 : at; }

    // How many columns a cell, or the empty columns beside the cells, cover afterwards.
    std::uint64_t spanOf(const Place& old, bool isCell) const {
        if (kind == Kind::Delete) {
            const std::uint64_t first = std::max(old.column, at);
            const std::uint64_t end = std::min(old.end(), at + count);
            return old.span - (end > first ? end - first : 0);
        }
        const bool isAcross = old.column < at && at < old.end();
        const bool isLike = old.column <= like() && like() < old.end();
        return old.span + (isAcross || (isLike && !isCell) ? count : 0);
    }
};

// The table with a new grid and rows that fit it. New cells get these marks.
Table withColumns(const Table& old, const ColumnChange& change, std::vector<Emu> grid,
                  const ColumnWidths& oldWidths, const ColumnWidths& newWidths, IdSource& ids,
                  const Ref<RevisionMarks>& marks = nullptr);
// The table without these columns. It gets narrower, or with `keepsWidth` the others get wider.
Table withoutColumns(const Table& old, std::size_t first, std::size_t end, bool keepsWidth, IdSource& ids);

// The table of the area with this many new rows beside it, as insertRows() makes them.
Table withNewRows(const EditContext& context, const TableArea& area, RowSide side, std::size_t count);
// The same for columns, before the area in the grid or after it, as insertColumns() makes them. Refuses more
// than DocumentLimits::tableColumns.
Result<Table> withNewColumns(const EditContext& context, const TableArea& area, bool isBefore,
                             std::size_t count);

// How many of the first rows of the old version of a table are left in the new one.
std::size_t rowsLeftBefore(const Table& old, const Table& now, std::size_t row);

// The start of the cell nearest to this place, in the nearest row with cells, of two the lower one, but
// behind tables in it. A cell that is hidden by a merge stands for the one that shows. Nothing if the table
// has no cells.
std::optional<Position> placeNear(const std::vector<Ref<Row>>& rows, std::size_t row, std::uint64_t column);
// The start of the first paragraph behind the table.
std::optional<Position> placeBehindTable(const Document& document, BlockId table);

// Makes the table of the area this one, or takes it away if no cell is left. The caret goes to the cell
// nearest to the place.
void replaceTable(Draft& draft, const TableArea& area, Table changed, std::size_t row, std::size_t column);

} // namespace de
