#include "layout/table_widths.h"

#include "layout/region.h"

#include <algorithm>
#include <cstdint>
#include <numeric>

namespace de {

namespace {

// So that a column without content can be seen and clicked.
constexpr Emu leastColumn = fromPoints(5);

Emu sumOf(const std::vector<Emu>& widths) { return std::accumulate(widths.begin(), widths.end(), Emu{0}); }

// The widths of the grid, as far as they make sense. Without any, equal parts of the region.
std::vector<Emu> gridWidths(const std::vector<Emu>& grid, Emu width) {
    std::vector<Emu> result;
    result.reserve(grid.size());
    for (const Emu each : grid)
        result.push_back(limited(each));
    return sumOf(result) > 0 ? result : equalParts(width, std::max<std::size_t>(grid.size(), 1));
}

// A length, or a part of the width of the region or the table. Empty if it says nothing.
std::optional<Emu> lengthOf(const std::optional<TableWidth>& asked, Emu whole) {
    if (!asked || asked->value <= 0)
        return {};
    if (asked->kind == WidthKind::Length)
        return limited(asked->value);
    constexpr std::int64_t hundredPercent = 5000;
    if (asked->kind == WidthKind::Percent)
        return limited(whole * std::min(asked->value, 100 * hundredPercent) / hundredPercent);
    return {};
}

struct Needs {
    std::vector<Emu> least, most; // of each column
};

// Makes the columns so wide that together they have `asked`, each by its share of `shares`.
void widen(std::vector<Emu>& widths, std::size_t first, std::size_t end, Emu asked,
           const std::vector<Emu>& shares) {
    const auto at = [](auto& list, std::size_t index) {
        return list.begin() + static_cast<std::ptrdiff_t>(index);
    };
    const Emu missing = asked - std::accumulate(at(widths, first), at(widths, end), Emu{0});
    if (missing <= 0)
        return;
    const std::vector<Emu> own(at(shares, first), at(shares, end));
    const std::vector<Emu> more = sumOf(own) > 0 ? scaledTo(own, missing) : equalParts(missing, end - first);
    for (std::size_t i = first; i < end; ++i)
        widths[i] += more[i - first];
}

Needs needsOf(const std::vector<Emu>& grid, const std::vector<const RowNeeds*>& rows, Emu whole) {
    const std::size_t count = grid.size();
    Needs result{std::vector<Emu>(count, 0), std::vector<Emu>(count, 0)};
    std::vector<Emu> asked(count, 0);
    std::vector<bool> isUsed(count, false);
    std::vector<const CellNeeds*> wide; // over several columns
    for (const RowNeeds* row : rows)
        for (const CellNeeds& cell : *row) {
            if (cell.place.column >= count)
                continue;
            const auto column = static_cast<std::size_t>(cell.place.column);
            if (cell.place.span > 1) {
                wide.push_back(&cell);
                continue;
            }
            isUsed[column] = true;
            result.least[column] = std::max(result.least[column], cell.content.least);
            result.most[column] = std::max(result.most[column], cell.content.most);
            asked[column] = std::max(asked[column], lengthOf(cell.width, whole).value_or(0));
        }
    for (std::size_t i = 0; i < count; ++i) {
        result.least[i] = std::max(result.least[i], leastColumn);
        if (asked[i] > 0)
            result.most[i] = asked[i];
        else if (!isUsed[i]) // the grid is all that is known, as for one that rows leave empty
            result.most[i] = grid[i];
        result.most[i] = std::max(result.most[i], result.least[i]);
    }
    std::ranges::stable_sort(wide, {}, [](const CellNeeds* cell) { return cell->place.span; });
    for (const CellNeeds* cell : wide) {
        const auto first = static_cast<std::size_t>(cell->place.column);
        const auto end = static_cast<std::size_t>(std::min<std::uint64_t>(cell->place.end(), count));
        widen(result.least, first, end, cell->content.least, grid);
        widen(result.most, first, end, lengthOf(cell->width, whole).value_or(cell->content.most), grid);
        for (std::size_t i = first; i < end; ++i)
            result.most[i] = std::max(result.most[i], result.least[i]);
    }
    return result;
}

std::vector<Emu> fittedWidths(const TableProps& table, const std::vector<Emu>& grid,
                              const std::vector<const RowNeeds*>& rows, Emu width) {
    const std::optional<Emu> asked = lengthOf(table.width, width);
    const Needs needs = needsOf(grid, rows, asked.value_or(width));
    const Emu least = sumOf(needs.least), most = sumOf(needs.most);
    const Emu target = std::max(asked.value_or(std::min(most, width)), std::min(least, width));
    if (least >= target)
        return scaledTo(needs.least, target);
    if (most <= target)
        return asked ? scaledTo(needs.most, target) : needs.most;
    std::vector<Emu> over = needs.most;
    for (std::size_t i = 0; i < over.size(); ++i)
        over[i] -= needs.least[i];
    std::vector<Emu> result = scaledTo(over, target - least);
    for (std::size_t i = 0; i < result.size(); ++i)
        result[i] += needs.least[i];
    return result;
}

} // namespace

std::vector<Emu> tableColumns(const TableProps& table, const std::vector<Emu>& grid,
                              const std::vector<const RowNeeds*>& rows, Emu width) {
    const std::vector<Emu> known = gridWidths(grid, width);
    const std::vector<Emu> widths = rows.empty() ? known : fittedWidths(table, known, rows, width);
    const Emu room = width - sumOf(widths);
    const Alignment alignment = table.alignment.value_or(Alignment::Start);
    Emu start = limited(table.indent.value_or(0), -maxLength);
    if (alignment == Alignment::Center)
        start = room / 2;
    else if (alignment == Alignment::End)
        start = room;
    const bool isRight = table.rightToLeft.value_or(false);
    std::vector<Emu> result;
    result.reserve(widths.size() + 1);
    result.push_back(isRight ? width - start : start);
    for (const Emu each : widths)
        result.push_back(result.back() + (isRight ? -each : each));
    return result;
}

ContentWidths tableNeeds(const TableProps& table, const std::vector<Emu>& grid,
                         const std::vector<const RowNeeds*>& rows) {
    const Emu indent = limited(table.indent.value_or(0));
    if (rows.empty()) {
        const Emu all = indent + sumOf(gridWidths(grid, fromPoints(72)));
        return {all, all};
    }
    const Needs needs = needsOf(gridWidths(grid, fromPoints(72)), rows, 0);
    ContentWidths result{indent + sumOf(needs.least), indent + sumOf(needs.most)};
    if (table.width && table.width->kind == WidthKind::Length)
        result.most = std::max(result.least, indent + lengthOf(table.width, 0).value_or(0));
    return result;
}

} // namespace de
