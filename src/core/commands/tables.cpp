#include "core/commands/tables.h"

#include <algorithm>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <utility>

namespace de {

namespace {

// Where a cell is in the grid. 64 bits, so that no span can overflow a sum.
struct Place {
    std::uint64_t column = 0, span = 1;

    auto operator<=>(const Place&) const = default;
};

// One per cell, from left to right.
std::vector<Place> placesOf(const Row& row) {
    std::vector<Place> result;
    std::uint64_t column = row.props->gridBefore.value_or(0);
    for (const Ref<Cell>& cell : row.cells) {
        const Place place{column, std::max(cell->props->gridSpan.value_or(1), 1U)};
        result.push_back(place);
        column += place.span;
    }
    return result;
}

std::uint64_t widthOf(const Row& row) {
    const std::vector<Place> places = placesOf(row);
    const std::uint64_t end =
        places.empty() ? row.props->gridBefore.value_or(0) : places.back().column + places.back().span;
    return end + row.props->gridAfter.value_or(0);
}

bool continues(const Cell& cell) { return cell.props->verticalMerge == VerticalMerge::Continue; }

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

std::vector<Ref<Row>> withoutRows(const std::vector<Ref<Row>>& rows, const std::vector<bool>& isGoing) {
    std::vector<Ref<Row>> result;
    // The cells of the rows just removed that a merge could start in, or go on from one that is lost. Any
    // cell that continues none may: it needs no mark for that (4.3, rule 5).
    std::vector<Place> lost;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        const std::vector<Place> places = placesOf(*rows[i]);
        const auto isLost = [&](std::size_t cell) {
            return continues(*rows[i]->cells[cell]) && std::ranges::find(lost, places[cell]) != lost.end();
        };
        std::vector<Place> stillLost;
        for (std::size_t cell = 0; isGoing[i] && cell < places.size(); ++cell)
            if (isLost(cell) || !continues(*rows[i]->cells[cell]))
                stillLost.push_back(places[cell]);
        if (!isGoing[i]) {
            result.push_back(withCells(rows[i], [&](std::size_t cell, CellProps& props) {
                if (!isLost(cell))
                    return false;
                props.verticalMerge = VerticalMerge::Start;
                return true;
            }));
        }
        lost = std::move(stillLost);
    }
    return result;
}

} // namespace de
