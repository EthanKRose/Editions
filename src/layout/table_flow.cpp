#include "layout/table_flow.h"

#include "layout/inline_content_cache.h"
#include "layout/paragraph_stack.h"

#include <algorithm>
#include <memory>
#include <utility>
#include <variant>

namespace de {

// A block of a cell, with those of controls and contents lists around it: a leaf or a row.
struct TableFlow::Unit {
    std::size_t leaf = 0; // the first one of a row
    const Table* table = nullptr;
    std::uint32_t row = 0;
    std::size_t tableLeaf = 0; // the first one of the table
    bool isHidden = false;
};

// The content of a cell, or of the part of it that is on a page.
struct TableFlow::CellFlow {
    Content content;
    Emu height = 0;
    std::uint32_t lines = 0; // a finished row of a nested table is at least one
    bool isDone = true;
    BreakState next;
};

// ---- The content of cells ----

std::uint32_t TableFlow::notesIn(std::size_t leaf, std::size_t end) {
    std::uint32_t result = 0;
    for (; leaf < end; ++leaf)
        if (const Leaf& each = state_.leaves->all[leaf]; each.hasNotes)
            result += static_cast<std::uint32_t>(std::ranges::count_if(
                cache_.content(state_.document, state_.derived, each)->items, &InlineItem::isNumberedNote));
    return result;
}

std::vector<TableFlow::Unit> TableFlow::unitsOf(const BlockList& blocks, std::size_t leaf) {
    std::vector<Unit> result;
    const auto addAll = [&](const auto& again, const BlockList& list) -> void {
        for (const Block& block : list) {
            if (const auto* table = std::get_if<Ref<Table>>(&block)) {
                Unit unit{leaf, table->get(), 0, leaf};
                for (const Ref<Row>& row : (*table)->rows) {
                    result.push_back(unit);
                    ++unit.row;
                    unit.leaf += leavesIn(*row);
                }
                leaf = unit.leaf;
            } else if (const auto* wrapper = std::get_if<Ref<Wrapper>>(&block)) {
                again(again, (*wrapper)->children);
            } else if (const auto* field = std::get_if<Ref<FieldBlock>>(&block)) {
                again(again, (*field)->children);
            } else {
                result.push_back({leaf++});
            }
        }
    };
    addAll(addAll, blocks);
    // As on pages: a paragraph that is all hidden is left out, but the last one shows as an empty line if the
    // caret has no other place.
    bool hasText = false;
    for (Unit& unit : result) {
        const Leaf& first = state_.leaves->all[std::min(unit.leaf, state_.leaves->all.size() - 1)];
        unit.isHidden = !unit.table && cache_.isHidden(state_.document, state_.derived, first);
        hasText = hasText || unit.table || (first.paragraph && !unit.isHidden);
    }
    if (!hasText && !result.empty())
        result.back().isHidden = false;
    return result;
}

TableFlow::CellFlow TableFlow::flowCell(const Cell& cell, std::size_t leaf, std::uint32_t notesBefore,
                                        Emu width, const BreakState& from, Emu room, bool mustPlace) {
    // shortcut: each page of a cell looks at all of its blocks; keep the units if cells of thousands of
    // paragraphs turn up.
    const std::vector<Unit> units = unitsOf(cell.children, leaf);
    const auto shownFrom = [&units](std::size_t index) {
        while (index < units.size() && units[index].isHidden)
            ++index;
        return index;
    };
    const auto propsOf = [&](std::size_t index) { // empty for all but a paragraph
        return index < units.size() && !units[index].table
                   ? cache_.props(state_.document, state_.leaves->all[units[index].leaf])
                   : emptyOf<ParagraphProps>();
    };
    const auto isJoined = [&](std::size_t above, std::size_t below) {
        return isOneBox(*propsOf(above), *propsOf(below), width);
    };

    CellFlow result;
    std::vector<Flow> flows; // of the lines in the stack
    flows.reserve(units.size());
    std::vector<StackedLines> stack;
    struct Placed {
        std::size_t item = 0;
        BlockId block;
    };
    std::vector<Placed> placed; // where each part of the stack is; nothing for rows
    std::size_t i = shownFrom(from.block);
    BreakState inside = from;
    if (i != from.block)
        inside = {};
    const bool isStart = from == BreakState();
    bool isInBox = false;
    if (!isStart && inside.line == 0)
        for (std::size_t above = i; above-- > 0;)
            if (!units[above].isHidden) {
                isInBox = isJoined(above, i);
                break;
            }
    Ref<ParagraphProps> above; // of what is right above; null at the top
    Emu y = 0, below = 0;      // the end of it, and how far the lines of a table reach over that
    TableAt nested;
    std::size_t counted = leaf; // the notes before this leaf are in notesBefore
    const auto stop = [&](std::size_t index, std::uint32_t line, std::vector<BreakState> cells) {
        result.isDone = false;
        result.next = {static_cast<std::uint32_t>(index), line, std::move(cells)};
    };

    while (result.isDone && i < units.size()) {
        const Unit& unit = units[i];
        notesBefore += notesIn(counted, unit.leaf);
        counted = unit.leaf;
        const bool isForced = mustPlace && result.lines == 0;
        if (unit.table) {
            const bool isBelowRow = above && nested.table == unit.table && units[i - 1].table == unit.table;
            if (nested.table != unit.table)
                nested = at(*unit.table, columnsOf(*unit.table, unit.tableLeaf, width));
            const Ref<ParagraphProps>& props = emptyOf<ParagraphProps>();
            const Emu top = y + (isBelowRow ? 0 : below + (above ? gapBetween(*above, *props, false) : 0));
            std::optional<PlacedRows> rows =
                place(nested, unit.row, unit.leaf, notesBefore, inside.cells.empty() ? nullptr : &inside,
                      room - top, isForced, isBelowRow);
            inside = {};
            if (!rows) {
                stop(i, 0, {});
                break;
            }
            append(result.content, rows->content, {0, top});
            result.lines += std::max(rows->lines, rows->rows > 0 ? 1U : 0U);
            stack.push_back({nullptr, 0, 0, top, false});
            placed.emplace_back();
            y = top + rows->height;
            below = rows->below;
            above = props;
            i += rows->rows;
            if (rows->next)
                stop(i, 0, std::move(rows->next->cells));
            else
                i = shownFrom(i);
            continue;
        }

        flows.push_back(
            cache_.get(state_.document, state_.derived, state_.leaves->all[unit.leaf], width, notesBefore));
        const Flow& flow = flows.back();
        const std::vector<Ref<Line>>& lines = flow.layout->lines;
        const std::size_t next = shownFrom(i + 1);
        const bool isOpen = next < units.size() && isJoined(i, next);
        StackedLines part{&flow, std::min<std::size_t>(inside.line, lines.size() - 1), 0, y + below, isOpen};
        inside = {};
        if (above)
            part.y += gapBetween(*above, *flow.props, !stack.empty() && stack.back().isJoined);
        else if (part.first == 0) {
            const Emu line = isInBox ? 0 : roomOf(flow.props->borderTop.value_or(Border()));
            const Emu space = isStart ? spaceBetween(nullptr, *flow.props) : 0;
            part.y += line;
            part.y += isForced ? std::clamp<Emu>(room - part.y - lines.front()->height, 0, space) : space;
        }
        y = part.y;
        const Emu border = isOpen ? 0 : roomOf(flow.props->borderBottom.value_or(Border()));
        for (std::size_t line = part.first; line < lines.size(); ++line) {
            const Emu end = y + lines[line]->height + (line + 1 == lines.size() ? border : 0);
            if (end > room && !(mustPlace && result.lines == 0)) {
                stop(i, static_cast<std::uint32_t>(line), {});
                break;
            }
            y += lines[line]->height;
            ++part.count;
            ++result.lines;
        }
        if (part.count > 0) {
            placed.push_back({result.content.items.size(), state_.leaves->all[unit.leaf].id()});
            result.content.items.push_back({{0, part.y}, nullptr, width});
            stack.push_back(part);
            above = flow.props;
            below = 0;
        }
        if (result.isDone)
            i = next;
    }

    const bool isCut = !result.isDone && result.next.line > 0;
    const std::vector<std::optional<ParagraphBox>> boxes = boxesOf(stack, width, isInBox, isCut);
    for (std::size_t each = 0; each < stack.size(); ++each)
        if (stack[each].flow)
            result.content.items[placed[each].item].fragment =
                fragmentOf(placed[each].block, stack[each], boxes[each]);
    result.height = y + below;
    if (result.isDone) {
        result.next = {static_cast<std::uint32_t>(units.size()), 0, {}};
        if (above)
            result.height += gapBetween(*above, *emptyOf<ParagraphProps>(), false);
    }
    return result;
}

// ---- Rows ----

RowLayout TableFlow::frameOf(const TableAt& table, std::uint32_t row) {
    Ref<RowLook> held[2], lower[2];
    const RowPair up = pairOf(*table.table, row, held), down = pairOf(*table.table, row + 1, lower);
    const Row& node = *up.below;
    const RowLook& look = *up.belowLook;
    RowPair touching = up; // the row that is right above it on the page
    Ref<RowLook> header;
    if (table.header && table.header->below == row) {
        header = lookOf(*table.table, table.header->last);
        touching = {table.table->rows[table.header->last].get(), header.get(), up.below, up.belowLook, true};
    }
    const std::vector<Emu>& columns = *table.columns;

    RowLayout result;
    result.top = linesAcross(table.props, touching, columns);
    result.bottom = linesAcross(table.props, down, columns);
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

namespace {

// How far lines reach below this height, except for those that a row of an exact height cuts off.
Emu overflowOf(const Content& content, Emu height) {
    Emu result = 0;
    for (const PlacedFragment& item : content.items)
        if (item.cell == noCell || !content.cells[item.cell].isClipped) {
            const PlacedLine& last = item.fragment->lines.back();
            result = std::max(result, item.origin.y + last.y + last.line->height - height);
        }
    return result;
}

} // namespace

void TableFlow::fill(RowLayout& layout, const Row& row, std::size_t leaf, std::uint32_t notesBefore,
                     const BreakState* from, Emu room, bool mustPlace) {
    layout.height = layout.roomAbove;
    for (std::size_t i = 0; i < row.cells.size(); ++i) {
        RowCell& cell = layout.cells[i];
        const std::size_t end = leaf + leavesIn(row.cells[i]->children);
        Emu around = layout.roomAbove + cell.marginTop + cell.marginBottom;
        if (cell.isMergedUp) { // as high as an empty line, since the row may have nothing else
            cell.content = emptyOf<Content>();
            if (end > leaf)
                cell.contentHeight = cache_
                                         .get(state_.document, state_.derived, state_.leaves->all[end - 1],
                                              cell.contentWidth, notesBefore)
                                         .layout->lines.front()
                                         ->height;
        } else {
            CellFlow flow = flowCell(*row.cells[i], leaf, notesBefore, cell.contentWidth,
                                     from ? from->cells[i] : BreakState(), room - around, mustPlace);
            layout.lines += flow.lines;
            layout.isDone = layout.isDone && flow.isDone;
            cell.contentHeight = flow.height;
            cell.next = std::move(flow.next);
            if (mustPlace) { // margins higher than the page give way to the first line, the lower one first
                const Emu missing = overflowOf(flow.content, room - around);
                const Emu lower = std::min(missing, cell.marginBottom);
                const Emu upper = std::min(missing - lower, cell.marginTop);
                cell.marginBottom -= lower;
                cell.marginTop -= upper;
                around -= lower + upper;
            }
            cell.content = std::make_shared<const Content>(std::move(flow.content));
        }
        layout.height = std::max(layout.height, around + cell.contentHeight);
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
    const bool isSame = known->layout && *known->columns == *table.columns &&
                        (!known->hasNotes || known->notesBefore == notesBefore);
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
        fill(layout, *rows[row], leaf, notesBefore, nullptr, anyRoom, false);
        layout.height = layout.isExact ? layout.least : std::max(layout.height, layout.least);
        entry.columns = table.columns;
        entry.notesBefore = notesBefore;
        entry.layout = std::make_shared<const RowLayout>(std::move(layout));
    }
    Ref<RowLayout> result = entry.layout;
    cache_.rows().put(std::make_shared<const RowEntry>(std::move(entry)));
    return result;
}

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
    fill(part, *table.table->rows[row], leaf, notesBefore, from, inside, mustPlace);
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
