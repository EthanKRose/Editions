#include "layout/table_flow.h"

#include "layout/inline_content_cache.h"
#include "layout/paragraph_stack.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace de {

// ---- Rows ----

RowLayout TableFlow::frameOf(const TableAt& table, std::uint32_t row, bool isCut) {
    Ref<RowLook> held[2], lower[2];
    const RowPair up = pairOf(*table.table, row, held), down = pairOf(*table.table, row + 1, lower);
    const Row& node = *up.below;
    const RowLook& look = *up.belowLook;
    RowPair touching = up; // the row that is right above it on the page
    touching.isApart = isCut;
    Ref<RowLook> header;
    if (table.header && table.header->below == row) {
        header = lookOf(*table.table, table.header->last);
        touching = {table.table->rows[table.header->last].get(), header.get(), up.below, up.belowLook, true};
    }
    const std::vector<Emu>& columns = *table.columns;

    RowLayout result;
    const bool isKnown = !header && !isCut && held[0] && last_.above == held[0] && last_.below == held[1] &&
                         last_.columns == table.columns;
    result.top = isKnown ? std::move(last_.lines) : linesAcross(table.props, touching, columns);
    result.bottom = linesAcross(table.props, down, columns);
    last_ = {lower[0], lower[1], table.columns, result.bottom};
    result.down = linesDown(table.props, node, look, columns, 0);
    for (const TableLine& line : result.top)
        result.roomAbove = std::max(result.roomAbove, line.rect.height);
    for (const TableLine& line : result.bottom)
        result.roomBelow = std::max(result.roomBelow, line.rect.height);
    result.isWhole = look.props.cantSplit.value_or(false);
    if (look.props.heightRule.value_or(HeightRule::Auto) != HeightRule::Auto)
        result.least = limited(look.props.height.value_or(0));
    result.isExact = result.least > 0 && look.props.heightRule == HeightRule::Exactly;

    const auto edge = [&columns](std::uint64_t column) {
        return columns[static_cast<std::size_t>(std::min<std::uint64_t>(column, columns.size() - 1))];
    };
    const bool isRight = table.props.rightToLeft.value_or(false);
    result.cells.reserve(node.cells.size());
    for (std::size_t i = 0; i < node.cells.size(); ++i) {
        const CellProps& props = look.cells[i];
        RowCell cell;
        cell.place = look.places[i];
        const auto [left, right] = std::minmax({edge(cell.place.column), edge(cell.place.end())});
        cell.x = cell.contentX = left;
        cell.width = right - left;
        cell.isMergedUp = de::isMergedUp(up, i);
        if (down.below) {
            const auto same = std::ranges::lower_bound(down.belowLook->places, cell.place);
            cell.isMergedDown =
                same != down.belowLook->places.end() && *same == cell.place &&
                de::isMergedUp(down, static_cast<std::size_t>(same - down.belowLook->places.begin()));
        }
        const Emu start = limited(props.marginStart.value_or(0)), end = limited(props.marginEnd.value_or(0));
        cell.contentWidth = cell.width;
        if (start + end < cell.width) {
            cell.contentX += isRight ? end : start;
            cell.contentWidth -= start + end;
        }
        cell.marginTop = limited(props.marginTop.value_or(0));
        cell.marginBottom = limited(props.marginBottom.value_or(0));
        cell.alignment = props.verticalAlignment.value_or(VerticalAlignment::Top);
        cell.shading = props.shading.value_or(Shading());
        result.cells.push_back(std::move(cell));
    }
    return result;
}

Emu TableFlow::overflowOf(const Content& content, Emu height) {
    Emu result = 0;
    for (const PlacedFragment& item : content.items)
        if (item.cell == noCell || !content.cells[item.cell].isClipped) {
            const PlacedLine& last = item.fragment->lines.back();
            result = std::max(result, item.origin.y + last.y + last.line->height - height);
        }
    return result;
}

void TableFlow::fill(RowLayout& layout, const Row& row, std::size_t leaf, std::uint32_t notesBefore,
                     const BreakState* from, Emu room, bool mustPlace, const RowLayout* known) {
    layout.height = layout.roomAbove;
    for (std::size_t i = 0; i < row.cells.size(); ++i) {
        RowCell& cell = layout.cells[i];
        const std::size_t end = leaf + leavesIn(row.cells[i]->children);
        if (cell.isMergedUp) { // as high as an empty line, since the row may have nothing else
            cell.content = emptyOf<Content>();
            if (end > leaf)
                cell.contentHeight = cache_
                                         .get(state_.document, state_.derived, state_.leaves->all[end - 1],
                                              cell.contentWidth, notesBefore)
                                         .layout->lines.front()
                                         ->height;
        } else if (known && known->cells[i].leastWidth <= cell.contentWidth &&
                   cell.contentWidth <= known->cells[i].mostWidth) {
            const RowCell& old = known->cells[i];
            Content content = *old.content;
            for (PlacedFragment& item : content.items)
                item.width = cell.contentWidth;
            cell.lines = old.lines;
            layout.lines += cell.lines;
            cell.content = std::make_shared<const Content>(std::move(content));
            cell.contentHeight = old.contentHeight;
            cell.next = old.next;
            cell.leastWidth = old.leastWidth;
            cell.mostWidth = old.mostWidth;
        } else {
            flowInto(cell, row.cells[i]->children, leaf, notesBefore, from ? from->cells[i] : BreakState(),
                     room - layout.roomAbove, mustPlace);
            layout.lines += cell.lines;
            layout.isDone = layout.isDone && cell.isDone;
        }
        layout.height = std::max(layout.height,
                                 layout.roomAbove + cell.marginTop + cell.marginBottom + cell.contentHeight);
        notesBefore += notesIn(leaf, end);
        leaf = end;
    }
}

Ref<RowLayout> TableFlow::rowOf(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                std::uint32_t notesBefore) {
    const std::vector<Ref<Row>>& rows = table.table->rows;
    const Ref<RowEntry> known = textOf(*table.table, row, leaf);
    const bool isBelowHeader = table.header && table.header->below == row;
    const Ref<Row> above = isBelowHeader ? rows[table.header->last] : row > 0 ? rows[row - 1] : nullptr;
    const Ref<Row> below = row + 1 < rows.size() ? rows[row + 1] : nullptr;
    const NumberFormat format =
        leaf < state_.leaves->all.size() ? state_.leaves->all[leaf].noteFormat : NumberFormat::Decimal;
    const bool hasSameText =
        known->layout &&
        (!known->hasNotes || (known->notesBefore == notesBefore && known->noteFormat == format));
    const bool isSame = hasSameText && *known->columns == *table.columns;
    if (isSame && known->above == above && known->below == below && known->isBelowHeader == isBelowHeader)
        return known->layout;

    RowLayout layout = frameOf(table, row);
    RowEntry entry = *known;
    entry.above = above;
    entry.below = below;
    entry.isBelowHeader = isBelowHeader;
    // Neighbours count only by what they do to the borders and to merged cells.
    const auto isAlike = [](const RowCell& a, const RowCell& b) {
        return a.isMergedUp == b.isMergedUp && a.isMergedDown == b.isMergedDown;
    };
    if (!isSame || known->layout->top != layout.top || known->layout->bottom != layout.bottom ||
        !std::ranges::equal(known->layout->cells, layout.cells, isAlike)) {
        fill(layout, *rows[row], leaf, notesBefore, nullptr, anyRoom, false,
             hasSameText ? known->layout.get() : nullptr);
        layout.height = layout.isExact ? layout.least : std::max(layout.height, layout.least);
        entry.columns = table.columns;
        entry.notesBefore = notesBefore;
        entry.noteFormat = format;
        entry.layout = std::make_shared<const RowLayout>(std::move(layout));
    }
    Ref<RowLayout> result = entry.layout;
    cache_.rows().put(std::make_shared<const RowEntry>(std::move(entry)));
    return result;
}

} // namespace de
