#include "core/commands/change_resolver.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <utility>
#include <vector>

// Resolving tracked changes of rows, cells and their properties (SPEC 6.5, steps 1 and 3).

namespace de {

namespace {

template <class T> Ref<T> shared(T value) { return std::make_shared<const T>(std::move(value)); }

} // namespace

// --- Properties. The structure and the widths stay as they are now.

Ref<TableProps> oldProps(const Table& table) {
    TableProps result = *table.propsChange->old;
    result.width = table.props->width;
    return shared(std::move(result));
}
Ref<RowProps> oldProps(const Row& row) {
    RowProps result = *row.propsChange->old;
    result.gridBefore = row.props->gridBefore;
    result.gridAfter = row.props->gridAfter;
    result.widthBefore = row.props->widthBefore;
    result.widthAfter = row.props->widthAfter;
    return shared(std::move(result));
}
Ref<CellProps> oldProps(const Cell& cell) {
    CellProps result = *cell.propsChange->old;
    result.gridSpan = cell.props->gridSpan;
    result.verticalMerge = cell.props->verticalMerge;
    result.width = cell.props->width;
    return shared(std::move(result));
}

namespace {

// Returns whether there was a record to resolve.
template <class Node> bool resolveRecord(Node& node, const ChangeScope& scope) {
    if (!node.propsChange || !scope.takesRecord(node.propsChange->info, scope.touches(node.id)))
        return false;
    if (scope.isReject())
        node.props = oldProps(node);
    node.propsChange = nullptr;
    return true;
}

// --- Which cells go

struct CellFate {
    std::size_t row = 0, cell = 0;
    Place place;
    ChangeScope::Taken taken = {};
    const ChangeMark* deleted = nullptr; // held by the table
    bool isRowGoing = false;
    bool isGoing = false;
    std::optional<ChangeMark> open = {}; // it only gets narrower, and this deletion is still to be resolved
    bool isFreed = false;                // it is no longer deleted
};

bool isAllIn(const Place& place, const std::vector<bool>& columns) {
    const auto begin = columns.begin();
    return std::all_of(begin + static_cast<std::ptrdiff_t>(place.column),
                       begin + static_cast<std::ptrdiff_t>(place.end()), [](bool value) { return value; });
}
void setColumns(std::vector<bool>& columns, const Place& place) {
    for (std::uint64_t i = place.column; i < place.end(); ++i)
        columns.at(static_cast<std::size_t>(i)) = true;
}

// A wide cell can be marked because its columns went one by one. Narrower cells tell which of these deletions
// are accepted and which are open, so it depends on them alone whether it goes.
void keepOpen(std::vector<CellFate>& cells, std::size_t columns) {
    std::vector<CellFate*> deleted;
    for (CellFate& cell : cells)
        if (cell.deleted && cell.place.span > 0)
            deleted.push_back(&cell);
    const auto spanOf = [](const CellFate* cell) { return cell->place.span; };
    std::ranges::stable_sort(deleted, {}, spanOf);
    std::vector<bool> isAccepted(columns, false);
    std::vector<const ChangeMark*> open(columns, nullptr);
    for (auto first = deleted.begin(); first != deleted.end();) {
        const auto end = std::ranges::upper_bound(first, deleted.end(), spanOf(*first), {}, spanOf);
        for (auto each = first; each != end; ++each) {
            CellFate& cell = **each;
            for (std::uint64_t i = cell.place.column; cell.isGoing && i < cell.place.end(); ++i) {
                const auto column = static_cast<std::size_t>(i);
                if (open[column] && !isAccepted[column]) {
                    cell.isGoing = false;
                    cell.open = *open[column];
                }
            }
        }
        for (auto each = first; each != end; ++each) {
            const CellFate& cell = **each;
            for (std::uint64_t i = cell.place.column; i < cell.place.end(); ++i) {
                if (cell.isGoing)
                    isAccepted[static_cast<std::size_t>(i)] = true;
                else if (!cell.open)
                    open[static_cast<std::size_t>(i)] = cell.deleted;
            }
        }
        first = end;
    }
}

// Cells that reach out of one whose deletion is rejected keep their text as well.
void freeWider(std::vector<CellFate>& cells) {
    std::set<Place> rejected; // not more than there are pairs of columns
    for (const CellFate& cell : cells)
        if (cell.taken.deleted)
            rejected.insert(cell.place);
    for (CellFate& cell : cells) {
        const Place& place = cell.place;
        cell.isFreed = cell.deleted &&
                       (cell.taken.deleted || std::ranges::any_of(rejected, [&place](const Place& other) {
                            return place.column < other.end() && other.column < place.end() &&
                                   (place.column < other.column || other.end() < place.end());
                        }));
    }
}

// The columns that a cell which goes covers, but none that stays and lies in such columns alone. Cells in
// rows that go count too: their marks may be the only ones left that name the column.
std::vector<bool> columnsGoing(const std::vector<CellFate>& cells, std::size_t columns) {
    std::vector<bool> result(columns, false);
    for (const CellFate& cell : cells)
        if (cell.isGoing)
            setColumns(result, cell.place);
    std::vector<bool> kept(columns, false);
    for (const CellFate& cell : cells)
        if (!cell.isGoing && !cell.isRowGoing && isAllIn(cell.place, result))
            setColumns(kept, cell.place);
    for (std::size_t i = 0; i < columns; ++i)
        result[i] = result[i] && !kept[i];
    return result;
}

// --- The rows

// The cell with the columns and the width of a neighbour.
Ref<Cell> withColumnsOf(const Cell& cell, const Cell& gone) {
    CellProps props = *cell.props;
    props.gridSpan = props.gridSpan.value_or(1) + gone.props->gridSpan.value_or(1);
    const std::optional<TableWidth>& more = gone.props->width;
    if (props.width && more && props.width->kind == more->kind)
        props.width->value += more->value;
    Cell result = cell;
    result.props = shared(std::move(props));
    return shared(std::move(result));
}

// Each cell that goes gives its columns to the left neighbour, or to the right one if it is first. One always
// stays.
Ref<Row> withoutCells(const Ref<Row>& row, const std::unordered_set<BlockId>& going) {
    const auto isGoing = [&going](const Ref<Cell>& cell) { return going.contains(cell->id); };
    if (std::ranges::none_of(row->cells, isGoing))
        return row;
    std::vector<Ref<Cell>> cells;
    std::vector<Ref<Cell>> first;
    for (const Ref<Cell>& cell : row->cells) {
        if (!isGoing(cell)) {
            cells.push_back(cell);
            for (const Ref<Cell>& each : std::exchange(first, {}))
                cells.back() = withColumnsOf(*cells.back(), *each);
        } else if (cells.empty()) {
            first.push_back(cell);
        } else {
            cells.back() = withColumnsOf(*cells.back(), *cell);
        }
    }
    Row result = *row;
    result.cells = std::move(cells);
    return shared(std::move(result));
}

// A merge that goes on below a cell which goes starts again there. Otherwise it could go on in the neighbour
// that gets the cell's place, and hide its own text.
void startMergesBelow(std::vector<Ref<Row>>& rows, const std::unordered_set<BlockId>& going) {
    std::vector<Place> gone; // in the row above, in order
    for (Ref<Row>& row : rows) {
        const std::vector<Place> places = placesOf(*row);
        std::vector<Place> now;
        Row changed = *row;
        bool isChanged = false;
        for (std::size_t i = 0; i < places.size(); ++i) {
            Ref<Cell>& cell = changed.cells[i];
            if (going.contains(cell->id)) {
                now.push_back(places[i]);
            } else if (cell->props->verticalMerge == VerticalMerge::Continue &&
                       std::ranges::binary_search(gone, places[i])) {
                CellProps props = *cell->props;
                props.verticalMerge = VerticalMerge::Start;
                Cell start = *cell;
                start.props = shared(std::move(props));
                cell = shared(std::move(start));
                isChanged = true;
            }
        }
        gone = std::move(now);
        if (isChanged)
            row = shared(std::move(changed));
    }
}

// The table without these rows, cells and columns.
// `isWithText`: see withoutRows().
Table withoutParts(Table table, const std::vector<bool>& isRowGoing, const std::vector<bool>& isWithText,
                   const std::vector<bool>& isColumnGoing, const std::unordered_set<BlockId>& cells,
                   bool keepsWidth, IdSource& ids, DroppedParagraphs& dropped) {
    if (std::ranges::find(isRowGoing, true) != isRowGoing.end())
        table.rows = withoutRows(table.rows, isRowGoing, dropped, isWithText);
    if (table.rows.empty())
        return table;
    for (std::size_t end = isColumnGoing.size(); end > 0; --end) {
        const std::size_t last = end;
        while (end > 0 && isColumnGoing[end - 1])
            --end;
        if (end < last)
            table = withoutColumns(table, end, last, keepsWidth, ids);
        if (end == 0)
            break;
    }
    if (!cells.empty()) {
        startMergesBelow(table.rows, cells);
        for (Ref<Row>& row : table.rows)
            row = withoutCells(row, cells);
    }
    return table;
}

} // namespace

bool resolveMarks(Ref<RevisionMarks>& marks, Ref<RunProps>& props, const ChangeScope::Taken& taken,
                  bool isReject) {
    const bool isGoing = isReject ? taken.inserted : taken.deleted;
    if (!taken.inserted && !taken.deleted && !taken.formatted)
        return false;
    RevisionMarks left = *marks;
    if (taken.formatted) {
        if (isReject)
            props = left.formatted->old;
        left.formatted = nullptr;
    }
    if (!isGoing && taken.inserted)
        left.inserted.reset();
    if (!isGoing && taken.deleted)
        left.deleted.reset();
    const bool isAny = left.inserted || left.deleted || left.formatted;
    marks = isAny ? std::make_shared<const RevisionMarks>(std::move(left)) : nullptr;
    return isGoing;
}

TableLeft resolvedTable(const Ref<Table>& old, const ChangeScope& scope, IdSource& ids) {
    Table table = *old;
    bool isChanged = resolveRecord(table, scope);
    const bool isMarked = std::ranges::any_of(table.rows, [](const Ref<Row>& row) {
        return row->marks || row->propsChange || std::ranges::any_of(row->cells, [](const Ref<Cell>& cell) {
                   return cell->marks || cell->propsChange;
               });
    });
    if (!isMarked)
        return {isChanged ? shared(std::move(table)) : old, {}, {}};
    table = *repairTable(shared(std::move(table))); // a slice can come from anywhere

    // What the marks say, and what that means for wide cells.
    const std::vector<Ref<Row>> rows = table.rows; // holds the marks
    const auto goes = [&scope](const ChangeScope::Taken& taken) {
        return scope.isReject() ? taken.inserted : taken.deleted;
    };
    std::vector<ChangeScope::Taken> takenRows;
    std::vector<CellFate> cells;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const Row& row = *rows[i];
        takenRows.push_back(scope.taken(row.marks, scope.covers(row.id)));
        const std::vector<Place> places = placesOf(row);
        for (std::size_t j = 0; j < places.size(); ++j) {
            const Ref<RevisionMarks>& marks = row.cells[j]->marks;
            CellFate cell{i, j, places[j], scope.taken(marks, scope.covers(row.cells[j]->id))};
            cell.deleted = marks && marks->deleted ? &*marks->deleted : nullptr;
            cell.isRowGoing = goes(takenRows.back());
            cell.isGoing = goes(cell.taken);
            cells.push_back(std::move(cell));
        }
    }
    if (scope.isReject())
        freeWider(cells);
    else
        keepOpen(cells, table.grid.size());

    // The same rows and cells without what is resolved.
    TableLeft result;
    std::vector<bool> isRowGoing;
    std::vector<bool> isWithText; // a row that goes because each of its cells does
    std::unordered_set<BlockId> going;
    auto cell = cells.begin();
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const auto end = cell + static_cast<std::ptrdiff_t>(rows[i]->cells.size());
        const bool isGone =
            goes(takenRows[i]) ||
            (cell != end && std::all_of(cell, end, [](const CellFate& each) { return each.isGoing; }));
        isRowGoing.push_back(isGone);
        isWithText.push_back(!goes(takenRows[i]));
        if (isGone) {
            result.goneRows.push_back(rows[i]);
            cell = end;
            continue;
        }
        Row row = *rows[i];
        bool isRowChanged = resolveRecord(row, scope);
        const Ref<RevisionMarks> marks = row.marks;
        Ref<RunProps> none;
        resolveMarks(row.marks, none, takenRows[i], scope.isReject());
        isRowChanged = isRowChanged || row.marks != marks;
        for (; cell != end; ++cell) {
            Ref<Cell>& held = row.cells[cell->cell];
            if (cell->isGoing) {
                result.goneCells.push_back(held);
                going.insert(held->id);
                continue;
            }
            Cell now = *held;
            bool isCellChanged = resolveRecord(now, scope);
            if (cell->taken.inserted || cell->open || cell->isFreed) {
                RevisionMarks left = *now.marks;
                if (cell->taken.inserted)
                    left.inserted.reset();
                if (cell->open || cell->isFreed)
                    left.deleted = cell->open;
                if (left != *now.marks) { // the open deletion may be the very one that it has
                    now.marks =
                        left.inserted || left.deleted || left.formatted ? shared(std::move(left)) : nullptr;
                    isCellChanged = true;
                }
            }
            if (isCellChanged) {
                held = shared(std::move(now));
                isRowChanged = true;
            }
        }
        if (isRowChanged) {
            table.rows[i] = shared(std::move(row));
            isChanged = true;
        }
    }

    const std::vector<bool> isColumnGoing = columnsGoing(cells, table.grid.size());
    if (!result.goneRows.empty() || !going.empty()) {
        table = withoutParts(std::move(table), isRowGoing, isWithText, isColumnGoing, going, scope.isReject(),
                             ids, result.dropped);
        if (table.rows.empty())
            return result;
        isChanged = true;
    }
    result.table = old;
    if (isChanged)
        result.table = repairTable(shared(std::move(table)));
    return result;
}

} // namespace de
