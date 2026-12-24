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
#include <set>
#include <tuple>
#include <utility>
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

bool isLine(const std::optional<Border>& border) { return border && border->style != BorderStyle::None; }

// The borders that the cells have themselves, also from the style, but not those of the table.
class OwnBorders {
public:
    OwnBorders(const Document& document, const Table& table) : document_(document), table_(table) {}

    std::optional<Border> of(Index at, Side side) {
        const Row& row = *table_.rows[at.row];
        const TablePlace place{
            table_.props, static_cast<std::uint32_t>(at.row), static_cast<std::uint32_t>(table_.rows.size()),
            static_cast<std::uint32_t>(at.cell), static_cast<std::uint32_t>(row.cells.size())};
        return resolver_.cell(document_, row.cells[at.cell]->props, place).*fieldOf(side);
    }
    TableProps ofTable() { return resolver_.table(document_, table_.props); }

private:
    const Document& document_;
    const Table& table_;
    StyleResolver resolver_;
};

// New borders, kept until all are known, since the change of a cell is recorded once.
class NewBorders {
public:
    explicit NewBorders(const Table& table) : table_(table), now_(table.rows.size()) {}

    void set(Index at, Side side, const Border& border) {
        std::vector<std::optional<CellProps>>& row = now_[at.row];
        row.resize(table_.rows[at.row]->cells.size());
        std::optional<CellProps>& props = row[at.cell];
        if (!props)
            props = *table_.rows[at.row]->cells[at.cell]->props;
        (*props).*fieldOf(side) = border;
    }

    Transaction transaction(const EditContext& context) const {
        Revisions revisions(context);
        std::vector<Ref<Row>> rows = table_.rows;
        for (std::size_t i = 0; i < rows.size(); ++i) {
            Row row = *rows[i];
            for (std::size_t j = 0; j < now_[i].size(); ++j)
                if (const std::optional<CellProps>& props = now_[i][j];
                    props && *props != *row.cells[j]->props)
                    row.cells[j] = std::make_shared<const Cell>(
                        revisions.formatted(*row.cells[j], std::make_shared<const CellProps>(*props)));
            if (row.cells != rows[i]->cells)
                rows[i] = std::make_shared<const Row>(std::move(row));
        }
        const std::optional<ReplaceChildren> step =
            stepForChanged(table_.id, 0, table_.rows, rows, std::equal_to<>());
        return step ? Transaction{{*step}, context.selection, UndoLabel::TableFormat} : Transaction{};
    }

private:
    const Table& table_;
    std::vector<std::vector<std::optional<CellProps>>> now_;
};

} // namespace

AreaBorders bordersOf(const EditContext& context) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    OwnBorders own(context.document, *area->table);
    const TableProps look = own.ofTable();
    AreaBorders result, first;
    const Lines lines(*area);
    lines.each([&](const Line& line) {
        std::optional<Border> shown = own.of(line.at, line.side);
        for (const Index& other : lines.beyond(line))
            if (const std::optional<Border> theirs = own.of(other, opposite(line.side));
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
    NewBorders now(*area->table);
    const Lines lines(*area);
    lines.each([&](const Line& line) {
        const std::optional<Border>& border = borders.*line.which;
        if (!border)
            return;
        now.set(line.at, line.side, *border);
        for (const Index& other : lines.beyond(line))
            now.set(other, opposite(line.side), *border);
    });
    return now.transaction(context);
}

Transaction changeBorders(const EditContext& context,
                          const std::function<std::optional<Border>(std::optional<Border> AreaBorders::* line,
                                                                    const Border& now)>& change) {
    const std::optional<TableArea> area = touchedArea(context.document, context.selection);
    if (!area)
        return {};
    OwnBorders own(context.document, *area->table);
    const TableProps look = own.ofTable();
    NewBorders now(*area->table);
    const Lines lines(*area);
    // Each side once: a cell over many columns is beyond the lines of all cells below it.
    std::set<std::tuple<std::size_t, std::size_t, Side>> seen;
    const auto changeSide = [&](const Line& line, const std::vector<Index>& beyond) {
        if (!seen.emplace(line.at.row, line.at.cell, line.side).second)
            return;
        std::optional<Border> shown = own.of(line.at, line.side);
        if (!shown && std::ranges::none_of(beyond, [&](const Index& other) {
                return own.of(other, opposite(line.side)).has_value();
            }))
            shown = ofTable(look, line);
        if (!isLine(shown))
            return;
        if (const std::optional<Border> border = change(line.which, *shown))
            now.set(line.at, line.side, *border);
    };
    lines.each([&](const Line& line) {
        const std::vector<Index> beyond = lines.beyond(line);
        changeSide(line, beyond);
        for (const Index& other : beyond) {
            const Line back{other, opposite(line.side), line.which, line.isTableEdge};
            if (!seen.contains({other.row, other.cell, back.side}))
                changeSide(back, lines.beyond(back));
        }
    });
    return now.transaction(context);
}

} // namespace de
