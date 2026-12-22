#include "core/commands/revisions.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <type_traits>
#include <utility>
#include <variant>
#include <vector>

// Deleting columns with tracking on (SPEC 6.4). Cells have marks of their own, and what is in them has none.

namespace de {

namespace {

// A cell that goes with the deleted columns.
struct Inside {
    std::size_t row = 0, cell = 0;
    std::size_t first = 0, end = 0; // its columns, from the first deleted one on; none for a wide one
    bool isWide = false;            // lies also in columns deleted before
    bool isMine = false;            // and may go for real
};

bool isDeleted(const Ref<RevisionMarks>& marks) { return marks && marks->deleted; }

// Calls visit(row, cell, place, marks of the cell) for all cells.
template <class Visit> void eachCell(const Table& table, const Visit& visit) {
    for (std::size_t row = 0; row < table.rows.size(); ++row) {
        const std::vector<Place> places = placesOf(*table.rows[row]);
        for (std::size_t cell = 0; cell < places.size(); ++cell)
            visit(row, cell, places[cell], table.rows[row]->cells[cell]->marks);
    }
}

bool liesIn(const Place& place, const std::vector<bool>& columns) {
    for (std::uint64_t i = place.column; i < place.end(); ++i)
        if (!columns.at(static_cast<std::size_t>(i)))
            return false;
    return true;
}

void setColumns(std::vector<bool>& columns, const Place& place) {
    for (std::uint64_t i = place.column; i < place.end(); ++i)
        columns.at(static_cast<std::size_t>(i)) = true;
}

// The columns that go when all deletions are accepted (SPEC 6.5, step 3). Marks in deleted rows count too.
std::vector<bool> deletedColumns(const Table& table) {
    std::vector<bool> result(table.grid.size(), false);
    eachCell(table, [&](std::size_t, std::size_t, const Place& place, const Ref<RevisionMarks>& marks) {
        if (isDeleted(marks))
            setColumns(result, place);
    });
    std::vector<bool> kept(result.size(), false);
    eachCell(table, [&](std::size_t row, std::size_t, const Place& place, const Ref<RevisionMarks>& marks) {
        if (!isDeleted(marks) && !isDeleted(table.rows[row]->marks) && liesIn(place, result))
            setColumns(kept, place);
    });
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] = result[i] && !kept[i];
    return result;
}

std::vector<Inside> cellsInside(const Table& table, const TableArea& area) {
    std::vector<bool> going = deletedColumns(table);
    for (std::size_t i = area.firstColumn; i < area.endColumn; ++i)
        going.at(i) = true;
    std::vector<Inside> result;
    eachCell(table, [&](std::size_t row, std::size_t cell, const Place& place, const Ref<RevisionMarks>&) {
        if (place.end() <= area.firstColumn || place.column >= area.endColumn || !liesIn(place, going))
            return;
        if (place.column < area.firstColumn || place.end() > area.endColumn)
            result.push_back({row, cell, 0, 0, true});
        else
            result.push_back({row, cell, static_cast<std::size_t>(place.column) - area.firstColumn,
                              static_cast<std::size_t>(place.end()) - area.firstColumn});
    });
    return result;
}

// Whether the marks of the node, or of any paragraph end, row or cell in it, pass the test. Recurses with the
// nesting of blocks, which importers and commands cap (SPEC 5.5, 8.6).
template <class Node, class Test> bool holdsMarks(const Node& node, const Test& test) {
    if constexpr (requires { node.marks; })
        if (test(node.marks))
            return true;
    if constexpr (std::is_same_v<Node, Paragraph>) {
        return test(node.mark.marks);
    } else if constexpr (holdsBlocks<Node>) {
        for (const Block& block : node.children)
            if (std::visit([&test](const auto& child) { return holdsMarks(*child, test); }, block))
                return true;
        return false;
    } else if constexpr (std::is_same_v<Node, OpaqueBlock>) {
        return false;
    } else {
        return std::ranges::any_of(childrenOf(node),
                                   [&test](const auto& child) { return holdsMarks(*child, test); });
    }
}

// The columns in which only cells of mine lie: one flag for each deleted one. A cell goes with all of its
// columns or stays.
std::vector<bool> columnsOfMine(const std::vector<Inside>& cells, std::size_t count) {
    std::vector<bool> result(count, false);
    const auto areAll = [&result](const Inside& cell) {
        for (std::size_t i = cell.first; i < cell.end; ++i)
            if (!result[i])
                return false;
        return true;
    };
    const auto set = [&result](const Inside& cell, bool value) {
        for (std::size_t i = cell.first; i < cell.end; ++i)
            result[i] = value;
    };
    for (const Inside& cell : cells)
        if (cell.isMine)
            set(cell, true);
    // Each round but the last takes a column out, so there are few.
    for (bool isDone = false; !isDone;) {
        isDone = true;
        for (const Inside& cell : cells) {
            const bool isAny = std::any_of(result.begin() + static_cast<std::ptrdiff_t>(cell.first),
                                           result.begin() + static_cast<std::ptrdiff_t>(cell.end),
                                           [](bool value) { return value; });
            // One of somebody else that also lies in other columns gets narrower.
            if (isAny && cell.isMine != areAll(cell)) {
                set(cell, false);
                isDone = false;
            }
        }
    }
    return result;
}

} // namespace

bool Revisions::holdsOthers(const Cell& cell) const {
    const auto isOthers = [this](const Ref<RevisionMarks>& marks) {
        return marks && marks->inserted && !isMine(marks);
    };
    bool result = holdsMarks(cell, isOthers);
    walk(cell.children, [&](BlockId /*id*/, const Paragraph* paragraph) {
        if (!paragraph || result)
            return;
        std::size_t object = 0;
        std::uint32_t begin = 0;
        for (const Run& run : paragraph->runs) {
            result = result || isOthers(run.marks);
            for (; begin < run.end; ++begin) {
                if (paragraph->text[begin] != objectCharacter)
                    continue;
                const InlineObject& each = paragraph->objects[object++];
                PairCounts pairs;
                countPairs({each}, pairs);
                result = result || (!pairs.empty() && !goesForReal(each, run.marks));
            }
        }
    });
    return result;
}

void Revisions::deleteColumns(Draft& draft, const TableArea& area, IdSource& ids) {
    const Document before = draft.document();
    const std::optional<BlockPath> path = findNode(before, area.table->id);
    if (!path)
        return;
    Table changed = *area.table;
    std::vector<Inside> cells = cellsInside(changed, area);

    PairCounts pairs; // of the field markers in these cells
    for (const Inside& each : cells)
        walk(changed.rows[each.row]->cells[each.cell]->children,
             [&pairs](BlockId /*id*/, const Paragraph* paragraph) {
                 if (paragraph)
                     countPairs(paragraph->objects, pairs);
             });
    if (!pairs.empty()) {
        shared_ = sharedPairs(*path->story);
        PairCounts all;
        walk(path->story->blocks, [&all](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                countPairs(paragraph->objects, all);
        });
        std::erase_if(pairs, [&all](const auto& pair) { return all.at(pair.first) == pair.second; });
    }

    for (Inside& each : cells) {
        const Row& row = *changed.rows[each.row];
        const Cell& cell = *row.cells[each.cell];
        each.isMine = (isMine(cell.marks) || isMine(row.marks)) && !holdsOthers(cell);
    }
    const std::vector<bool> isReal = columnsOfMine(cells, area.endColumn - area.firstColumn);
    for (std::size_t i = 0; i < cells.size();) {
        const std::size_t index = cells[i].row;
        std::vector<Ref<Cell>> now = changed.rows[index]->cells;
        bool isChanged = false;
        for (; i < cells.size() && cells[i].row == index; ++i) {
            Ref<Cell>& held = now[cells[i].cell];
            if ((cells[i].isMine && !cells[i].isWide && isReal[cells[i].first]) ||
                (held->marks && held->marks->deleted))
                continue;
            Cell cell = *held;
            cell.marks = deletedMarks(cell.marks);
            held = std::make_shared<const Cell>(std::move(cell));
            isChanged = true;
        }
        if (!isChanged)
            continue;
        Row row = *changed.rows[index];
        row.cells = std::move(now);
        changed.rows[index] = std::make_shared<const Row>(std::move(row));
    }

    const std::vector<Ref<Row>>& rows = area.table->rows;
    const bool isWholeMine =
        std::ranges::all_of(rows, [this](const Ref<Row>& row) { return isMine(row->marks); });
    for (std::size_t end = isReal.size(); end > 0;) {
        if (!isReal[end - 1]) {
            --end;
            continue;
        }
        std::size_t first = end;
        while (first > 0 && isReal[first - 1])
            --first;
        changed =
            withoutColumns(changed, area.firstColumn + first, area.firstColumn + end, !isWholeMine, ids);
        end = first;
    }
    const std::size_t row = rowsLeftBefore(*area.table, changed, area.firstRow);
    replaceTable(draft, area, std::move(changed), row, area.firstColumn);
    deletePartners(draft, std::move(pairs));
    deleteLoneMarkers(draft, before);
}

} // namespace de
