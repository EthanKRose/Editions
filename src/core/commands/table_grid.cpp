#include "core/commands/table_grid.h"

#include <algorithm>
#include <cmath>
#include <numeric>
#include <variant>

namespace de {

namespace {

// The largest length or percentage that is computed with: a thousand of them add up exactly in a double.
constexpr double maxValue = 1e12;

// The width of this kind, or the widest there can be.
TableWidth widthOf(WidthKind kind, std::int64_t value) {
    return {kind, std::min(value, kind == WidthKind::Percent ? widestPercent : widestLength)};
}

bool saysWidth(const TableWidth& width) {
    return width.value > 0 && (width.kind == WidthKind::Length || width.kind == WidthKind::Percent);
}

// The percentage in this, or 0 if it says something else, or is over nothing.
double shareIn(const WidthOver& each) {
    if (!each.width || !saysWidth(*each.width) || each.width->kind != WidthKind::Percent || each.old <= 0)
        return 0;
    return std::min(static_cast<double>(each.width->value), maxValue);
}

} // namespace

std::vector<Place> placesOf(const Row& row) {
    std::vector<Place> result;
    result.reserve(row.cells.size());
    std::uint64_t column = row.props->gridBefore.value_or(0);
    for (const Ref<Cell>& cell : row.cells) {
        result.push_back({column, std::max(cell->props->gridSpan.value_or(1), 1U)});
        column = result.back().end();
    }
    return result;
}

bool hasNoText(const Cell& cell) {
    return std::ranges::all_of(cell.children, [](const Block& block) {
        const auto* paragraph = std::get_if<Ref<Paragraph>>(&block);
        return paragraph && (*paragraph)->text.empty();
    });
}

std::pair<std::size_t, std::size_t> mergedRows(const std::vector<Ref<Row>>& rows, std::size_t row,
                                               std::size_t cell) {
    const Place place = placesOf(*rows[row])[cell];
    // Whether the row has a cell in the same columns that continues the one above it.
    const auto goesOn = [&](std::size_t index) {
        const std::vector<Place> places = placesOf(*rows[index]);
        const auto found = std::ranges::lower_bound(places, place);
        return found != places.end() && *found == place &&
               continues(*rows[index]->cells[static_cast<std::size_t>(found - places.begin())]);
    };
    std::size_t first = row;
    while (first > 0 && goesOn(first))
        --first;
    std::size_t end = row + 1;
    while (end < rows.size() && goesOn(end))
        ++end;
    return {first, end};
}

ColumnWidths::ColumnWidths(const std::vector<Emu>& grid) {
    edges_.reserve(grid.size() + 1);
    isUsable_ = std::ranges::any_of(grid, [](Emu width) { return width > 0; });
    for (const Emu width : grid)
        edges_.push_back(edges_.back() +
                         (isUsable_ ? std::clamp<Emu>(width, 0, maxSaneWidth) : fromPoints(72)));
}

ColumnWidths ColumnWidths::exactly(const std::vector<Emu>& widths) {
    ColumnWidths result;
    result.isUsable_ = true;
    result.edges_.reserve(widths.size() + 1);
    for (const Emu width : widths)
        result.edges_.push_back(result.edges_.back() + width);
    return result;
}

Emu ColumnWidths::of(std::uint64_t first, std::uint64_t end) const {
    return edges_[static_cast<std::size_t>(end)] - edges_[static_cast<std::size_t>(first)];
}

std::vector<Emu> ColumnWidths::all() const {
    std::vector<Emu> result(edges_.size());
    std::adjacent_difference(edges_.begin(), edges_.end(), result.begin());
    result.erase(result.begin());
    return result;
}

std::vector<Emu> scaledTo(const std::vector<Emu>& widths, Emu total) {
    const double sum = static_cast<double>(std::accumulate(widths.begin(), widths.end(), Emu{0}));
    std::vector<Emu> result;
    result.reserve(widths.size());
    Emu edge = 0;    // of the old columns
    Emu newEdge = 0; // rounded
    for (const Emu width : widths) {
        edge += width;
        const Emu next = std::llround(static_cast<double>(edge) / sum * static_cast<double>(total));
        result.push_back(next - newEdge);
        newEdge = next;
    }
    return result;
}

std::vector<Emu> equalParts(Emu total, std::size_t count) {
    return scaledTo(std::vector<Emu>(count, 1), total);
}

std::optional<TableWidth> inProportion(const std::optional<TableWidth>& width, Emu old, Emu now) {
    if (!width || !saysWidth(*width) || old <= 0 || now <= 0)
        return width;
    if (width->value == old)
        return widthOf(width->kind, now);
    const double exact =
        static_cast<double>(width->value) * (static_cast<double>(now) / static_cast<double>(old));
    return widthOf(width->kind, std::llround(std::min(exact, maxValue)));
}

std::vector<std::optional<TableWidth>> scaledRow(const std::vector<WidthOver>& row, Emu oldTable,
                                                 Emu newTable) {
    // The new shares follow from the new columns, up to one factor for all: rounded shares never fit the grid
    // exactly, and without it that error would grow with each change.
    double oldShares = 0;
    double newShares = 0;
    Emu oldColumns = 0;
    Emu newColumns = 0;
    const auto exactShare = [](const WidthOver& each) {
        return shareIn(each) * (static_cast<double>(each.now) / static_cast<double>(each.old));
    };
    for (const WidthOver& each : row) {
        if (shareIn(each) <= 0)
            continue;
        if (!each.isNew) {
            oldShares += shareIn(each);
            oldColumns += each.old;
        }
        newShares += exactShare(each);
        newColumns += each.now;
    }
    double factor = 1;
    if (newShares > 0 && newTable > 0)
        factor = oldShares / newShares * (static_cast<double>(newColumns) / static_cast<double>(newTable)) /
                 (static_cast<double>(oldColumns) / static_cast<double>(oldTable));

    std::vector<std::optional<TableWidth>> result;
    result.reserve(row.size());
    double edge = 0; // of the shares so far
    std::int64_t newEdge = 0;
    for (const WidthOver& each : row) {
        if (shareIn(each) <= 0 || each.now <= 0) {
            result.push_back(inProportion(each.width, each.old, each.now));
            continue;
        }
        edge += exactShare(each) * factor;
        const std::int64_t next = std::llround(std::min(edge, maxValue));
        result.push_back(widthOf(WidthKind::Percent, next - newEdge));
        newEdge = next;
    }
    return result;
}

} // namespace de
