#include "layout/table_flow.h"

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

// The part of TableFlow that puts rows below one another.
namespace de {

namespace {

// Cuts the nested cells and borders from these on to the cell that they are in. The painter cuts their text.
void cutTo(Content& content, const Rect& cell, std::size_t firstCell, std::size_t firstLine) {
    const auto cut = [&cell](Rect& rect) {
        const Emu left = cell.x, right = cell.x + cell.width;
        const Emu x = std::clamp(rect.x, left, right), y = std::clamp(rect.y, cell.y, cell.y + cell.height);
        rect = {x, y, std::clamp(rect.x + rect.width, left, right) - x,
                std::clamp(rect.y + rect.height, cell.y, cell.y + cell.height) - y};
    };
    for (std::size_t i = firstCell; i < content.cells.size(); ++i) {
        cut(content.cells[i].rect);
        content.cells[i].isClipped = true;
    }
    for (std::size_t i = firstLine; i < content.lines.size(); ++i)
        cut(content.lines[i].rect);
    const auto cutAway = std::ranges::remove_if(
        content.lines.begin() + static_cast<std::ptrdiff_t>(firstLine), content.lines.end(),
        [](const TableLine& line) { return line.rect.width == 0 || line.rect.height == 0; });
    content.lines.erase(cutAway.begin(), cutAway.end());
}

} // namespace

void TableFlow::add(PlacedRows& to, const TableAt& table, std::uint32_t row, const RowLayout& layout,
                    Emu height, const std::vector<Emu>* heights, bool isBelowRow) {
    const bool isClipped = layout.isExact && layout.isDone;
    for (std::size_t i = 0; i < layout.cells.size(); ++i) {
        const RowCell& cell = layout.cells[i];
        if (heights && cell.isMergedUp)
            continue;
        const Emu own = heights ? (*heights)[i] : height;
        CellBox box;
        box.rect = {cell.x, to.height, cell.width, own};
        box.table = table.table->id;
        box.row = row;
        box.column = static_cast<std::uint32_t>(cell.place.column);
        box.columns = static_cast<std::uint32_t>(cell.place.span);
        box.shading = cell.shading;
        box.isClipped = isClipped;
        const auto index = static_cast<std::uint32_t>(to.content.cells.size());
        const std::size_t firstLine = to.content.lines.size();
        to.content.cells.push_back(box);
        const Emu room = std::max<Emu>(
            own - layout.roomAbove - cell.marginTop - cell.marginBottom - cell.contentHeight, 0);
        const Emu lower = cell.alignment == VerticalAlignment::Center   ? room / 2
                          : cell.alignment == VerticalAlignment::Bottom ? room
                                                                        : 0;
        append(to.content, *cell.content,
               {cell.contentX, to.height + layout.roomAbove + cell.marginTop + lower}, index);
        if (isClipped)
            cutTo(to.content, box.rect, index + 1, firstLine);
    }
    const auto draw = [&to](const std::vector<TableLine>& lines, Emu y, Emu length) {
        for (TableLine line : lines) {
            line.rect.y = y;
            if (!line.isAcross)
                line.rect.height = length;
            to.content.lines.push_back(line);
        }
    };
    if (!isBelowRow)
        draw(layout.top, to.height, 0);
    draw(layout.down, to.height, height);
    draw(layout.bottom, to.height + height, 0);
    to.height += height;
    to.below = layout.roomBelow;
    to.lines += layout.lines;
}

std::optional<PlacedRows> TableFlow::placeMerged(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                                 std::uint32_t notesBefore, Emu room, bool isBelowRow) {
    struct Merge { // that goes on below the rows so far
        Place place;
        std::size_t row = 0, cell = 0; // of its first cell
        Emu missing = 0;               // of its height
    };
    std::vector<Merge> merges;
    std::vector<Ref<RowLayout>> layouts;
    std::vector<Emu> heights;
    std::vector<std::vector<Emu>> cells; // the height of each with those merged into it
    Emu total = 0;
    const auto neededBy = [](const RowLayout& layout, const RowCell& cell) {
        return layout.roomAbove + cell.marginTop + cell.contentHeight + cell.marginBottom;
    };
    do {
        const std::size_t index = layouts.size();
        layouts.push_back(rowOf(table, row + static_cast<std::uint32_t>(index), leaf, notesBefore));
        const RowLayout& layout = *layouts.back();
        const std::size_t end = leaf + leavesIn(*table.table->rows[row + index]);
        notesBefore += notesIn(leaf, end);
        leaf = end;
        Emu height = layout.least;
        std::vector<Merge> going;
        for (std::size_t i = 0; i < layout.cells.size(); ++i) {
            const RowCell& cell = layout.cells[i];
            const Emu needed = neededBy(layout, cell);
            if (cell.isMergedDown && !cell.isMergedUp) {
                going.push_back({cell.place, index, i, needed});
                if (!layout.isExact && !cell.content->items.empty()) // the row has at least one line of it
                    height = std::max(height,
                                      needed - cell.contentHeight +
                                          cell.content->items.front().fragment->lines.front().line->height);
            } else if (!layout.isExact)
                height = std::max(height, needed);
        }
        for (const RowCell& cell : layout.cells) {
            const auto merge = std::ranges::find(merges, cell.place, &Merge::place);
            if (!cell.isMergedUp || merge == merges.end())
                continue;
            if (cell.isMergedDown)
                going.push_back(*merge);
            else
                height = std::max(height, merge->missing);
        }
        for (const RowCell& cell : layout.cells) // now that the height is known
            if (const auto merge = std::ranges::find(merges, cell.place, &Merge::place);
                cell.isMergedUp && merge != merges.end())
                cells[merge->row][merge->cell] += height;
        for (Merge& merge : going)
            merge.missing -= height;
        merges = std::move(going);
        heights.push_back(height);
        cells.emplace_back(layout.cells.size(), height);
        total += height;
        if (total + layout.roomBelow > room)
            return {};
    } while (isMergedUp(*table.table, row + static_cast<std::uint32_t>(layouts.size())));

    PlacedRows result;
    for (std::size_t i = 0; i < layouts.size(); ++i)
        add(result, table, row + static_cast<std::uint32_t>(i), *layouts[i], heights[i], &cells[i],
            i > 0 || isBelowRow);
    result.rows = layouts.size();
    return result;
}

std::optional<PlacedRows> TableFlow::place(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                           std::uint32_t notesBefore, const BreakState* from, Emu room,
                                           bool mustPlace, bool isBelowRow) {
    PlacedRows result;
    result.rows = 1;
    Emu least = 0;
    if (!from) {
        if (!isMergedUp(*table.table, row) && isMergedUp(*table.table, row + 1))
            if (std::optional<PlacedRows> merged =
                    placeMerged(table, row, leaf, notesBefore, room, isBelowRow))
                return merged;
        const Ref<RowLayout> whole = rowOf(table, row, leaf, notesBefore);
        if (whole->height + whole->roomBelow <= room) {
            add(result, table, row, *whole, whole->height, nullptr, isBelowRow);
            return result;
        }
        if (!mustPlace && (whole->isWhole || whole->isExact))
            return {};
        least = whole->least;
    }
    RowLayout part = frameOf(table, row);
    const Emu inside = room - part.roomBelow;
    fill(part, *table.table->rows[row], leaf, notesBefore, from, inside, mustPlace, nullptr);
    // All of the text fits, so what is missing is only height: the row goes to the next page as a whole.
    if (!mustPlace && (part.isDone ? !from : part.lines == 0))
        return {};
    Emu height = part.height;
    if (part.isDone)
        height = std::max<Emu>(std::min(std::max(height, least), inside), part.roomAbove);
    if (mustPlace) // it has lines, although the cell around it may leave it no room
        for (const RowCell& cell : part.cells)
            height = std::max(height, part.roomAbove + cell.marginTop + overflowOf(*cell.content, 0));
    part.isExact = false;
    for (RowCell& cell : part.cells)
        cell.alignment = VerticalAlignment::Top;
    add(result, table, row, part, height, nullptr, isBelowRow);
    if (!part.isDone) {
        result.rows = 0;
        result.next.emplace();
        for (RowCell& cell : part.cells)
            result.next->cells.push_back(std::move(cell.next));
    }
    return result;
}

} // namespace de
