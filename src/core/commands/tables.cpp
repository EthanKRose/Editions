#include "core/commands/tables.h"

#include "core/commands/draft.h"
#include "core/commands/table_grid.h"
#include "core/edit/block_path.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <utility>
#include <variant>

namespace de {

namespace {

std::uint64_t widthOf(const Row& row) {
    const std::vector<Place> places = placesOf(row);
    return (places.empty() ? row.props->gridBefore.value_or(0) : places.back().end()) +
           row.props->gridAfter.value_or(0);
}

// The row with other properties for some cells: change(index, CellProps&) returns whether it changed them.
template <class Change> Ref<Row> withCells(const Ref<Row>& row, const Change& change) {
    std::vector<Ref<Cell>> cells = row->cells;
    for (std::size_t i = 0; i < cells.size(); ++i) {
        CellProps props = *cells[i]->props;
        if (!change(i, props))
            continue;
        Cell changed = *cells[i];
        changed.props = std::make_shared<const CellProps>(std::move(props));
        cells[i] = std::make_shared<const Cell>(std::move(changed));
    }
    if (cells == row->cells)
        return row;
    Row result = *row;
    result.cells = std::move(cells);
    return std::make_shared<const Row>(std::move(result));
}

// The cell when it starts the merge that `lost` did, if not null with what that shows. Its own text, which
// was hidden, comes behind that.
Ref<Cell> startOfMerge(const Cell& cell, const Cell* lost, DroppedParagraphs& dropped) {
    Cell result = cell;
    CellProps props = *cell.props;
    props.verticalMerge = VerticalMerge::Start;
    result.props = std::make_shared<const CellProps>(std::move(props));
    if (lost && hasNoText(cell)) {
        result.children = lost->children;
        std::optional<Position> first;
        walk(lost->children, [&first](BlockId id, const Paragraph* paragraph) {
            first = first || !paragraph ? first : Position{id, 0};
        });
        for (const Block& block : cell.children)
            dropped.emplace(blockId(block), first.value_or(Position{}));
    } else if (lost && !hasNoText(*lost)) {
        std::vector<Block> children(lost->children.begin(), lost->children.end());
        children.insert(children.end(), cell.children.begin(), cell.children.end());
        result.children = BlockList(children);
    }
    return std::make_shared<const Cell>(std::move(result));
}

// The cell, or the first one of the merge that hides it.
const Ref<Cell>& shownCell(const std::vector<Ref<Row>>& rows, std::size_t row, std::size_t cell) {
    const std::size_t first = mergedRows(rows, row, cell).first;
    const std::vector<Place> places = placesOf(*rows[first]);
    const auto same = std::ranges::find(places, placesOf(*rows[row])[cell]);
    return rows[first]->cells[static_cast<std::size_t>(same - places.begin())];
}

} // namespace

Ref<Table> repairTable(const Ref<Table>& table) {
    std::vector<Ref<Row>> rows;
    std::vector<Place> above;
    std::uint64_t width = table->grid.size();
    for (const Ref<Row>& row : table->rows) {
        std::vector<Place> places = placesOf(*row);
        width = std::max(width, widthOf(*row));
        rows.push_back(withCells(row, [&](std::size_t i, CellProps& props) {
            const bool isLone = props.verticalMerge == VerticalMerge::Continue &&
                                !std::ranges::binary_search(above, places[i]);
            const bool isEmpty = props.gridSpan == 0U;
            if (isLone)
                props.verticalMerge = VerticalMerge::Start;
            if (isEmpty)
                props.gridSpan.reset();
            return isLone || isEmpty;
        }));
        above = std::move(places);
    }
    if (rows == table->rows && width == table->grid.size())
        return table;
    Table result = *table;
    result.rows = std::move(rows);
    const Emu column = result.grid.empty() ? fromPoints(72) : result.grid.back();
    result.grid.resize(static_cast<std::size_t>(width), column);
    return std::make_shared<const Table>(std::move(result));
}

std::vector<Ref<Row>> withoutRows(const std::vector<Ref<Row>>& rows, const std::vector<bool>& isGoing,
                                  DroppedParagraphs& dropped, const std::vector<bool>& isWithText) {
    std::vector<Ref<Row>> result;
    // The cells of the rows just removed that a merge could start in, or go on from one that is lost, each
    // with the one whose text is left, or null. Any cell that continues none may start one: it needs no mark
    // for that (4.3, rule 5).
    using Lost = std::pair<Place, Ref<Cell>>;
    std::vector<Lost> lost; // from left to right
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const std::vector<Place> places = placesOf(*rows[i]);
        const bool isTextGoing = !isWithText.empty() && isWithText[i];
        std::vector<Lost> stillLost;
        std::vector<Ref<Cell>> cells = rows[i]->cells;
        for (std::size_t j = 0; j < cells.size(); ++j) {
            const auto above = std::ranges::lower_bound(lost, places[j], {}, &Lost::first);
            const bool isLost = continues(*cells[j]) && above != lost.end() && above->first == places[j];
            if (!isGoing[i] && isLost)
                cells[j] = startOfMerge(*cells[j], above->second.get(), dropped);
            else if (isGoing[i] && (isLost || !continues(*cells[j])))
                stillLost.emplace_back(places[j], isTextGoing ? nullptr : isLost ? above->second : cells[j]);
        }
        if (!isGoing[i] && cells == rows[i]->cells) {
            result.push_back(rows[i]);
        } else if (!isGoing[i]) {
            Row row = *rows[i];
            row.cells = std::move(cells);
            result.push_back(std::make_shared<const Row>(std::move(row)));
        }
        lost = std::move(stillLost);
    }
    return result;
}

namespace {

// The cell with a paragraph, and the row and table around that.
struct CellPlace {
    Ref<Table> table;
    std::size_t row = 0, cell = 0;
};

// The innermost first.
std::vector<CellPlace> cellsAround(const BlockPath& path) {
    std::vector<CellPlace> result;
    for (std::size_t i = 2; i < path.levels.size(); ++i)
        if (const auto* table = std::get_if<Ref<Table>>(&path.levels[i].node))
            result.push_back({*table, path.levels[i - 1].index, path.levels[i - 2].index});
    return result;
}

} // namespace

std::optional<TableArea> touchedArea(const Document& document, const Selection& selection) {
    const std::optional<BlockPath> anchor = findNode(document, selection.anchor.block);
    const std::optional<BlockPath> head = findNode(document, selection.head.block);
    if (!anchor || !head)
        return {};
    const std::vector<CellPlace> outer = cellsAround(*head);
    for (const CellPlace& one : cellsAround(*anchor)) {
        const auto other = std::ranges::find(outer, one.table, &CellPlace::table);
        if (other == outer.end())
            continue;
        const std::vector<Ref<Row>>& rows = one.table->rows;
        TableArea result{one.table, rows.size(), 0, one.table->grid.size(), 0};
        std::vector<std::pair<std::size_t, Place>> shown; // where the cells start that a reader sees
        for (const CellPlace* each : {&one, &*other}) {
            const Place place = placesOf(*rows[each->row]).at(each->cell);
            const auto [first, end] = mergedRows(rows, each->row, each->cell);
            shown.emplace_back(first, place);
            result.firstRow = std::min(result.firstRow, first);
            result.endRow = std::max(result.endRow, end);
            result.firstColumn = std::min(result.firstColumn, static_cast<std::size_t>(place.column));
            result.endColumn = std::max(result.endColumn, static_cast<std::size_t>(place.end()));
        }
        result.isOneCell = shown.front() == shown.back();
        return result;
    }
    return {};
}

std::optional<Selection> selectionOver(const TableArea& area) {
    const std::vector<Ref<Row>>& rows = area.table->rows;
    using Index = std::pair<std::size_t, std::size_t>; // of a row and of a cell in it
    std::optional<Index> first, last;
    for (std::size_t i = area.firstRow; i < area.endRow; ++i) {
        const std::vector<Place> places = placesOf(*rows[i]);
        for (std::size_t j = 0; j < places.size(); ++j) {
            if (places[j].column >= area.endColumn || places[j].end() <= area.firstColumn)
                continue;
            last = Index(i, j);
            first = first ? first : last;
        }
    }
    if (!first || !last)
        return {};
    const auto endsOf = [&rows](const Index& at) {
        std::pair<const Paragraph*, const Paragraph*> ends; // every cell has one
        walk(shownCell(rows, at.first, at.second)->children,
             [&ends](BlockId /*id*/, const Paragraph* paragraph) {
                 ends.first = ends.first ? ends.first : paragraph;
                 ends.second = paragraph ? paragraph : ends.second;
             });
        return ends;
    };
    const Paragraph& end = *endsOf(*last).second;
    return Selection{{endsOf(*first).first->id, 0}, {end.id, static_cast<std::uint32_t>(end.text.size())}};
}

std::optional<SelectedCells> selectedCells(const Document& document, const Selection& selection) {
    if (selection.anchor.block == selection.head.block) // without two walks at each keystroke
        return {};
    std::optional<TableArea> area = touchedArea(document, selection);
    if (!area || area->isOneCell)
        return {};
    SelectedCells result{*std::move(area), {}};
    const auto& [table, firstRow, endRow, firstColumn, endColumn, isOneCell] = result.area;
    for (std::size_t i = 0; i < endRow; ++i) {
        const std::vector<Place> places = placesOf(*table->rows[i]);
        for (std::size_t j = 0; j < places.size(); ++j) {
            const Ref<Cell>& cell = table->rows[i]->cells[j];
            if (places[j].column < endColumn && places[j].end() > firstColumn && !continues(*cell) &&
                (i >= firstRow || mergedRows(table->rows, i, j).second > firstRow))
                result.cells.push_back(cell);
        }
    }
    return result;
}

} // namespace de
