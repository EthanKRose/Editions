#include "core/commands/cell_borders.h"

#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/table_edit.h"
#include "core/commands/table_grid.h"
#include "core/commands/tables.h"
#include "core/style/resolver.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <vector>

namespace de {

namespace {

enum class Side : std::uint8_t { Top, Bottom, Start, End };
constexpr Side sides[] = {Side::Top, Side::Bottom, Side::Start, Side::End};

std::optional<Border> CellProps::* fieldOf(Side side) {
    switch (side) {
    case Side::Top:
        return &CellProps::borderTop;
    case Side::Bottom:
        return &CellProps::borderBottom;
    case Side::Start:
        return &CellProps::borderStart;
    case Side::End:
        break;
    }
    return &CellProps::borderEnd;
}
Side opposite(Side side) {
    switch (side) {
    case Side::Top:
        return Side::Bottom;
    case Side::Bottom:
        return Side::Top;
    case Side::Start:
        return Side::End;
    case Side::End:
        break;
    }
    return Side::Start;
}

struct Index {
    std::size_t row = 0, cell = 0;
};

// A side of a cell, and which of the lines of the area that is.
struct Line {
    Index at;
    Side side = Side::Top;
    std::optional<Border> AreaBorders::* which = nullptr;
    bool isTableEdge = false;
};

class Lines {
public:
    explicit Lines(const TableArea& area) : area_(area) {
        for (const Ref<Row>& row : area.table->rows)
            places_.push_back(placesOf(*row));
    }

    // Calls visit(line) for each side of the cells of the area, and of those beside it.
    template <class Visit> void each(const Visit& visit) const {
        for (std::size_t i = area_.firstRow; i < area_.endRow; ++i)
            for (std::size_t j = 0; j < places_[i].size(); ++j)
                if (touches(places_[i][j]))
                    for (const Side side : sides)
                        if (const auto line = lineOf({i, j}, side))
                            visit(*line);
    }

    // The cells on the other side of the line.
    std::vector<Index> beyond(const Line& line) const {
        const auto [row, cell] = line.at;
        std::vector<Index> result;
        if (line.side == Side::Start || line.side == Side::End) {
            if (line.side == Side::Start ? cell > 0 : cell + 1 < places_[row].size())
                result.push_back({row, line.side == Side::Start ? cell - 1 : cell + 1});
            return result;
        }
        if (line.side == Side::Top ? row == 0 : row + 1 == places_.size())
            return result;
        const std::size_t other = line.side == Side::Top ? row - 1 : row + 1;
        const Place& own = places_[row][cell];
        for (std::size_t j = 0; j < places_[other].size(); ++j)
            if (const Place& each = places_[other][j]; each.column < own.end() && each.end() > own.column)
                result.push_back({other, j});
        return result;
    }

private:
    bool touches(const Place& cell) const {
        return cell.column < area_.endColumn && cell.end() > area_.firstColumn;
    }
    std::optional<Line> lineOf(Index at, Side side) const {
        const Place& place = places_[at.row][at.cell];
        const std::vector<Ref<Row>>& rows = area_.table->rows;
        const auto goesOn = [&](std::size_t row) { // into the cell of the row above
            const auto same = std::ranges::find(places_[row], place);
            return same != places_[row].end() &&
                   continues(*rows[row]->cells[static_cast<std::size_t>(same - places_[row].begin())]);
        };
        Line result{at, side, &AreaBorders::insideV, false};
        switch (side) {
        case Side::Top:
            if (at.row > 0 && goesOn(at.row))
                return {};
            result.isTableEdge = at.row == 0;
            result.which = at.row == area_.firstRow ? &AreaBorders::top : &AreaBorders::insideH;
            break;
        case Side::Bottom:
            if (at.row + 1 < rows.size() && goesOn(at.row + 1))
                return {};
            result.isTableEdge = at.row + 1 == rows.size();
            result.which = at.row + 1 == area_.endRow ? &AreaBorders::bottom : &AreaBorders::insideH;
            break;
        case Side::Start:
            result.isTableEdge = at.cell == 0;
            if (at.cell == 0 || place.column <= area_.firstColumn)
                result.which = &AreaBorders::start;
            break;
        case Side::End:
            result.isTableEdge = at.cell + 1 == places_[at.row].size();
            if (result.isTableEdge || place.end() >= area_.endColumn)
                result.which = &AreaBorders::end;
            break;
        }
        return result;
    }

    const TableArea& area_;
    std::vector<std::vector<Place>> places_; // of all rows
};

std::optional<Border> ofTable(const TableProps& table, const Line& line) {
    const bool isAcross = line.side == Side::Top || line.side == Side::Bottom;
    if (!line.isTableEdge)
        return isAcross ? table.borderInsideH : table.borderInsideV;
    if (isAcross)
        return line.side == Side::Top ? table.borderTop : table.borderBottom;
    return line.side == Side::Start ? table.borderStart : table.borderEnd;
}

} // namespace

AreaBorders bordersOf(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    StyleResolver resolver;
    const Table& table = *area->table;
    const TableProps look = resolver.table(context.document, table.props);
    const auto ownOf = [&](Index at, Side side) {
        const Row& row = *table.rows[at.row];
        const TablePlace place{
            table.props, static_cast<std::uint32_t>(at.row), static_cast<std::uint32_t>(table.rows.size()),
            static_cast<std::uint32_t>(at.cell), static_cast<std::uint32_t>(row.cells.size())};
        return resolver.cell(context.document, row.cells[at.cell]->props, place).*fieldOf(side);
    };
    const auto isLine = [](const std::optional<Border>& border) {
        return border && border->style != BorderStyle::None;
    };
    AreaBorders result, first;
    const Lines lines(*area);
    lines.each([&](const Line& line) {
        std::optional<Border> shown = ownOf(line.at, line.side);
        for (const Index& other : lines.beyond(line))
            if (const std::optional<Border> theirs = ownOf(other, opposite(line.side));
                !isLine(shown) && (theirs || !shown))
                shown = theirs;
        const Border border = shown ? *shown : ofTable(look, line).value_or(Border());
        std::optional<Border>&known = first.*line.which, &common = result.*line.which;
        if (!known)
            known = common = border;
        else if (*known != border)
            common.reset();
    });
    return result;
}

Transaction applyBorders(const EditContext& context, const AreaBorders& borders) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    const Table& table = *area->table;
    // First all changes of a cell, since each is recorded once.
    std::vector<std::vector<std::optional<CellProps>>> now(table.rows.size());
    const auto set = [&](Index at, Side side, const Border& border) {
        std::vector<std::optional<CellProps>>& row = now[at.row];
        row.resize(table.rows[at.row]->cells.size());
        std::optional<CellProps>& props = row[at.cell];
        if (!props)
            props = *table.rows[at.row]->cells[at.cell]->props;
        (*props).*fieldOf(side) = border;
    };
    const Lines lines(*area);
    lines.each([&](const Line& line) {
        const std::optional<Border>& border = borders.*line.which;
        if (!border)
            return;
        set(line.at, line.side, *border);
        for (const Index& other : lines.beyond(line))
            set(other, opposite(line.side), *border);
    });
    Revisions revisions(context);
    std::vector<Ref<Row>> rows = table.rows;
    for (std::size_t i = 0; i < rows.size(); ++i) {
        Row row = *rows[i];
        for (std::size_t j = 0; j < now[i].size(); ++j)
            if (const std::optional<CellProps>& props = now[i][j]; props && *props != *row.cells[j]->props)
                row.cells[j] = std::make_shared<const Cell>(
                    revisions.formatted(*row.cells[j], std::make_shared<const CellProps>(*props)));
        if (row.cells != rows[i]->cells)
            rows[i] = std::make_shared<const Row>(std::move(row));
    }
    const std::optional<ReplaceChildren> step =
        stepForChanged(table.id, 0, table.rows, rows, std::equal_to<>());
    return step ? Transaction{{*step}, context.selection, UndoLabel::TableFormat} : Transaction{};
}

} // namespace de
