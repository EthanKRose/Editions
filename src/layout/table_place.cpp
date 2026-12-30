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

void TableFlow::addCell(PlacedRows& to, const TableAt& table, std::uint32_t row, const RowCell& cell,
                        Emu roomAbove, const Extent& extent, bool isClipped) {
    CellBox box;
    box.rect = {cell.x, to.height, cell.width, extent.height};
    box.table = table.table->id;
    box.row = row;
    box.rows = extent.rows;
    box.column = static_cast<std::uint32_t>(cell.place.column);
    box.columns = static_cast<std::uint32_t>(cell.place.span);
    box.shading = cell.shading;
    box.isClipped = isClipped;
    const auto index = static_cast<std::uint32_t>(to.content.cells.size());
    const std::size_t firstLine = to.content.lines.size();
    to.content.cells.push_back(box);
    const Emu room =
        std::max<Emu>(extent.height - roomAbove - cell.marginTop - cell.marginBottom - cell.contentHeight, 0);
    const Emu lower = cell.alignment == VerticalAlignment::Center   ? room / 2
                      : cell.alignment == VerticalAlignment::Bottom ? room
                                                                    : 0;
    append(to.content, *cell.content, {cell.contentX, to.height + roomAbove + cell.marginTop + lower}, index);
    if (isClipped)
        cutTo(to.content, box.rect, index + 1, firstLine);
}

void TableFlow::add(PlacedRows& to, const TableAt& table, std::uint32_t row, const RowLayout& layout,
                    Emu height, const std::vector<Extent>* extents, bool isBelowRow) {
    for (std::size_t i = 0; i < layout.cells.size(); ++i)
        if (!extents || !layout.cells[i].isMergedUp)
            addCell(to, table, row, layout.cells[i], layout.roomAbove,
                    extents ? (*extents)[i] : Extent{height}, layout.isExact && layout.isDone);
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

std::optional<PlacedRows> TableFlow::place(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                           std::uint32_t notesBefore, const BreakState* from, Emu room,
                                           bool mustPlace, bool isBelowRow) {
    if (isMergedUp(*table.table, row) || (row + 1 < table.end && isMergedUp(*table.table, row + 1)))
        return placeMerged(table, row, leaf, notesBefore, from, room, mustPlace, isBelowRow);
    PlacedRows result;
    result.rows = 1;
    Emu least = 0;
    if (!from) {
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
