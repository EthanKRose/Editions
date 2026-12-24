#include "layout/table_borders.h"

#include "layout/paragraph_box.h"

#include <algorithm>
#include <cstddef>
#include <optional>
#include <tuple>
#include <utility>

namespace de {

namespace {

// Of one of the two sides that meet at a line. No border: there is none, or no cell.
struct EdgeSide {
    Border border;
    bool isOfCell = false; // not of the table
};

// The number of a style in the standard's list, of which only some are in the model.
int numberOf(BorderStyle style) {
    switch (style) {
    case BorderStyle::None:
        return 0;
    case BorderStyle::Single:
        return 1;
    case BorderStyle::Thick:
        return 2;
    case BorderStyle::Double:
        return 3;
    case BorderStyle::Dotted:
        return 4;
    case BorderStyle::Dashed:
        return 5;
    case BorderStyle::DotDash:
        return 6;
    case BorderStyle::DotDotDash:
        return 7;
    case BorderStyle::Triple:
        return 8;
    case BorderStyle::Wave:
        return 18;
    }
    return 0;
}

// Larger is stronger. Of colors, the standard compares these three sums, the smaller one first.
auto strengthOf(const Border& border) {
    const std::uint32_t rgb = border.color.automatic ? 0 : border.color.rgb;
    const int red = static_cast<int>(rgb >> 16U & 0xFFU), green = static_cast<int>(rgb >> 8U & 0xFFU),
              blue = static_cast<int>(rgb & 0xFFU);
    const int number = numberOf(border.style);
    return std::tuple(number * lineCount(border), -number, lineWidth(border), -(red + blue + 2 * green),
                      -(blue + 2 * green), -green);
}

Border shown(const EdgeSide& first, const EdgeSide& second) {
    const Border& winner =
        first.isOfCell != second.isOfCell
            ? (first.isOfCell ? first : second).border
            : (strengthOf(second.border) > strengthOf(first.border) ? second : first).border;
    return winner.style == BorderStyle::None ? Border() : winner;
}

EdgeSide sideOf(const std::optional<Border>& ofCell, const std::optional<Border>& ofTable) {
    return ofCell ? EdgeSide{*ofCell, true} : EdgeSide{ofTable.value_or(Border()), false};
}

using Edge = std::optional<Border> CellProps::*;

// The upper or lower side of a cell. `isOuter`: no cell is there.
EdgeSide acrossOf(const TableProps& table, const CellProps& look, bool isTop, bool isOuter) {
    const std::optional<Border>& own = isTop ? look.borderTop : look.borderBottom;
    if (isOuter)
        return sideOf(own, isTop ? table.borderTop : table.borderBottom);
    return sideOf(own ? own : look.borderInsideH, table.borderInsideH);
}
EdgeSide downOf(const TableProps& table, const CellProps& direct, const CellProps& look, bool isStart,
                bool isOuter) {
    const Edge edge = isStart ? &CellProps::borderStart : &CellProps::borderEnd;
    if (isOuter)
        return sideOf(look.*edge, isStart ? table.borderStart : table.borderEnd);
    const bool isInside = !(direct.*edge) && look.borderInsideV;
    return sideOf(isInside ? look.borderInsideV : look.*edge, table.borderInsideV);
}

// The border at each edge of the cells, from the first to the last one.
Border borderAt(const TableProps& table, const Row& row, const RowLook& look, std::size_t edge) {
    const std::size_t count = row.cells.size();
    const auto side = [&](std::size_t cell, bool isStart) {
        return downOf(table, *row.cells[cell]->props, look.cells[cell], isStart, edge == 0 || edge == count);
    };
    if (edge == 0)
        return shown(side(0, true), EdgeSide());
    if (edge == count)
        return shown(side(count - 1, false), EdgeSide());
    return shown(side(edge - 1, false), side(edge, true));
}
// The same, by the column where the edge is; no border if there is none.
Border borderAtColumn(const TableProps& table, const Row* row, const RowLook* look, std::uint64_t column) {
    if (!row || row->cells.empty())
        return {};
    if (column == look->places.back().end())
        return borderAt(table, *row, *look, row->cells.size());
    const auto cell = std::ranges::lower_bound(look->places, column, {}, &Place::column);
    return cell == look->places.end() || cell->column != column
               ? Border()
               : borderAt(table, *row, *look, static_cast<std::size_t>(cell - look->places.begin()));
}

Emu at(const std::vector<Emu>& columns, std::uint64_t column) {
    return columns[static_cast<std::size_t>(std::min<std::uint64_t>(column, columns.size() - 1))];
}

} // namespace

bool isMergedUp(const RowPair& rows, std::size_t cellBelow) {
    return rows.above && !rows.isApart && continues(*rows.below->cells[cellBelow]) &&
           std::ranges::binary_search(rows.aboveLook->places, rows.belowLook->places[cellBelow]);
}

std::vector<TableLine> linesAcross(const TableProps& table, const RowPair& rows,
                                   const std::vector<Emu>& columns) {
    std::vector<std::uint64_t> edges;
    for (const RowLook* look : {rows.aboveLook, rows.belowLook})
        if (look)
            for (const Place& place : look->places) {
                edges.push_back(place.column);
                edges.push_back(place.end());
            }
    std::ranges::sort(edges);
    edges.erase(std::unique(edges.begin(), edges.end()), edges.end());

    struct Stretch {
        std::uint64_t from = 0, to = 0;
        Border border;
    };
    std::vector<Stretch> stretches;
    std::size_t above = 0, below = 0; // the next cells
    const auto cellAt = [](const RowLook* look, std::size_t& next, std::uint64_t column) {
        while (look && next < look->places.size() && look->places[next].end() <= column)
            ++next;
        return look && next < look->places.size() && look->places[next].column <= column;
    };
    for (std::size_t i = 0; i + 1 < edges.size(); ++i) {
        const bool isAbove = cellAt(rows.aboveLook, above, edges[i]);
        const bool isBelow = cellAt(rows.belowLook, below, edges[i]);
        if ((!isAbove && !isBelow) || (isBelow && isMergedUp(rows, below)))
            continue;
        const Border border =
            shown(isAbove ? acrossOf(table, rows.aboveLook->cells[above], false, !isBelow) : EdgeSide(),
                  isBelow ? acrossOf(table, rows.belowLook->cells[below], true, !isAbove) : EdgeSide());
        if (border.style == BorderStyle::None)
            continue;
        if (!stretches.empty() && stretches.back().to == edges[i] && stretches.back().border == border)
            stretches.back().to = edges[i + 1];
        else
            stretches.push_back({edges[i], edges[i + 1], border});
    }

    const auto cornerAt = [&](std::uint64_t column) {
        const Border upper = borderAtColumn(table, rows.above, rows.aboveLook, column);
        const Border lower = borderAtColumn(table, rows.below, rows.belowLook, column);
        return thicknessOf(lower) > thicknessOf(upper) ? lower : upper;
    };
    std::vector<TableLine> result;
    result.reserve(stretches.size());
    for (const Stretch& each : stretches) {
        Emu left = at(columns, each.from), right = at(columns, each.to);
        Border before = cornerAt(each.from), behind = cornerAt(each.to);
        if (right < left) {
            std::swap(left, right);
            std::swap(before, behind);
        }
        left -= thicknessOf(before) / 2;
        right += thicknessOf(behind) - thicknessOf(behind) / 2;
        result.push_back({{left, 0, right - left, thicknessOf(each.border)}, true, each.border, behind});
    }
    if (columns.front() > columns.back())
        std::ranges::reverse(result);
    return result;
}

std::vector<TableLine> linesDown(const TableProps& table, const Row& row, const RowLook& look,
                                 const std::vector<Emu>& columns, Emu height) {
    std::vector<TableLine> result;
    for (std::size_t edge = 0; edge <= row.cells.size() && !row.cells.empty(); ++edge) {
        const Border border = borderAt(table, row, look, edge);
        if (border.style == BorderStyle::None)
            continue;
        const std::uint64_t column =
            edge < row.cells.size() ? look.places[edge].column : look.places.back().end();
        const Emu thick = thicknessOf(border);
        result.push_back({{at(columns, column) - thick / 2, 0, thick, height}, false, border, {}});
    }
    return result;
}

} // namespace de
