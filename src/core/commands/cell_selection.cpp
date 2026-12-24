#include "core/commands/cell_selection.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// All that is in the cell.
Range contentOf(const Cell& cell) {
    const Paragraph* first = nullptr;
    const Paragraph* last = nullptr;
    walk(cell.children, [&](BlockId /*id*/, const Paragraph* paragraph) {
        first = first ? first : paragraph;
        last = paragraph ? paragraph : last;
    });
    return {{first->id, 0}, {last->id, static_cast<std::uint32_t>(last->text.size())}};
}

} // namespace

std::unordered_set<BlockId> paragraphsOf(const SelectedCells& selected) {
    std::unordered_set<BlockId> result;
    for (const Ref<Cell>& cell : selected.cells)
        walk(cell->children, [&result](BlockId id, const Paragraph* paragraph) {
            if (paragraph)
                result.insert(id);
        });
    return result;
}

Ref<Table> tableOf(const SelectedCells& selected) {
    const TableArea& area = selected.area;
    const std::vector<Ref<Row>>& rows = area.table->rows;
    Row first = *rows[area.firstRow];
    const std::vector<Place> places = placesOf(first);
    for (std::size_t i = 0; i < places.size(); ++i) {
        const std::size_t start = mergedRows(rows, area.firstRow, i).first;
        if (start == area.firstRow)
            continue;
        const std::vector<Place> above = placesOf(*rows[start]);
        const auto same = std::ranges::find(above, places[i]);
        if (same != above.end())
            first.cells[i] = rows[start]->cells[static_cast<std::size_t>(same - above.begin())];
    }
    Table result = *area.table;
    result.rows.assign(rows.begin() + static_cast<std::ptrdiff_t>(area.firstRow),
                       rows.begin() + static_cast<std::ptrdiff_t>(area.endRow));
    result.rows.front() = std::make_shared<const Row>(std::move(first));
    IdSource ids; // not used: no cell is new
    result = withoutColumns(result, area.endColumn, result.grid.size(), false, ids);
    result = withoutColumns(result, 0, area.firstColumn, false, ids);
    return repairTable(std::make_shared<const Table>(std::move(result)));
}

std::optional<Draft> withoutCells(const EditContext& context, bool isTracking, bool caretBehind) {
    const std::optional<SelectedCells> selected = selectedCells(context.document, context.selection);
    return selected ? std::optional(withoutCells(context, *selected, isTracking, caretBehind)) : std::nullopt;
}

Draft withoutCells(const EditContext& context, const SelectedCells& cells, bool isTracking,
                   bool caretBehind) {
    const auto [from, to] = contentOf(*cells.cells.front());
    Draft result(context.document, isTracking && caretBehind ? to : from);
    if (isTracking) {
        Revisions(context).deleteCells(result, cells);
        return result;
    }
    const std::unordered_set<Ref<Cell>> going(cells.cells.begin(), cells.cells.end());
    const Table& table = *cells.area.table;
    std::vector<Ref<Row>> rows = table.rows;
    for (Ref<Row>& row : rows) {
        Row now = *row;
        for (Ref<Cell>& cell : now.cells) {
            if (!going.contains(cell))
                continue;
            Cell empty = *cell;
            empty.children = emptied(cell->children);
            if (cell == cells.cells.front())
                result.moveCaret({blockId(empty.children.at(0)), 0});
            if (empty != *cell)
                cell = std::make_shared<const Cell>(std::move(empty));
        }
        if (now.cells != row->cells)
            row = std::make_shared<const Row>(std::move(now));
    }
    replaceChanged(result, table.id, 0, table.rows, rows, std::equal_to<>());
    deleteLoneMarkers(result, context.document);
    return result;
}

Ref<RunProps> lookOfCells(const EditContext& context) {
    const std::optional<SelectedCells> selected = selectedCells(context.document, context.selection);
    return selected ? firstLook(context.document, contentOf(*selected->cells.front()), context.tracking)
                    : nullptr;
}

} // namespace de
