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
    Emu leastWidth = 1, mostWidth = 0; // see RowCell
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

Ref<std::vector<TableFlow::Unit>> TableFlow::unitsOf(const BlockList& blocks, std::size_t leaf) {
    if (longCell_.blocks == &blocks && longCell_.leaf == leaf)
        return longCell_.units;
    const std::size_t firstLeaf = leaf;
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
    constexpr std::size_t many = 50; // the short cells beside a long one do not take its place
    auto units = std::make_shared<const std::vector<Unit>>(std::move(result));
    if (units->size() > many)
        longCell_ = {&blocks, firstLeaf, units};
    return units;
}

TableFlow::CellFlow TableFlow::flowCell(const BlockList& blocks, std::size_t leaf, std::uint32_t notesBefore,
                                        Emu width, const BreakState& from, Emu room, bool mustPlace) {
    const Ref<std::vector<Unit>> held = unitsOf(blocks, leaf);
    const std::vector<Unit>& units = *held;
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
    if (!isStart && inside.line == 0 && inside.from == 0)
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
        result.next = {static_cast<std::uint32_t>(index), line, std::move(cells),
                       index == from.block ? from.from : 0};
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
            if (!rows) { // one that has begun goes on from the same place later
                stop(i, 0, std::move(inside.cells));
                break;
            }
            inside = {};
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

        flows.push_back(cache_.get(state_.document, state_.derived, state_.leaves->all[unit.leaf], width,
                                   notesBefore, inside.from));
        const Flow& flow = flows.back();
        const std::vector<Ref<Line>>& lines = flow.layout->lines;
        const std::size_t next = shownFrom(i + 1);
        const bool isOpen = next < units.size() && isJoined(i, next);
        StackedLines part{&flow, std::min<std::size_t>(inside.line, lines.size() - 1), 0, y + below, isOpen};
        const bool isNew = part.first == 0 && inside.from == 0;
        inside = {};
        if (above)
            part.y += gapBetween(*above, *flow.props, !stack.empty() && stack.back().isJoined);
        else if (isNew) {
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

    if (std::ranges::all_of(
            stack, [](const StackedLines& part) { return part.flow && !hasBox(*part.flow->props); })) {
        result.leastWidth = 0;
        result.mostWidth = maxLength;
        for (const Flow& flow : flows) {
            result.leastWidth = std::max(result.leastWidth, flow.layout->leastWidth);
            result.mostWidth = std::min(result.mostWidth, flow.layout->mostWidth);
        }
    }
    const bool isCut = !result.isDone && result.next.line > 0;
    const std::vector<std::optional<ParagraphBox>> boxes =
        boxesOf(stack, width, isInBox || from.from > 0, isCut);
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

PlacedRows TableFlow::story(const BlockList& blocks, Emu width, const BreakState& from, Emu room,
                            bool mustPlace) {
    CellFlow flow = flowCell(blocks, 0, 0, width, from, room, mustPlace);
    PlacedRows result;
    result.content = std::move(flow.content);
    result.height = flow.height;
    result.lines = flow.lines;
    if (!flow.isDone)
        result.next = std::move(flow.next);
    return result;
}

std::optional<std::size_t> TableFlow::paragraphAt(const BlockList& blocks, const BreakState& at) {
    const Ref<std::vector<Unit>> held = unitsOf(blocks, 0);
    const std::vector<Unit>& units = *held;
    if (!at.cells.empty() || at.block >= units.size() || units[at.block].table ||
        !state_.leaves->all[units[at.block].leaf].paragraph)
        return {};
    return units[at.block].leaf;
}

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

void TableFlow::flowInto(RowCell& cell, const BlockList& blocks, std::size_t leaf, std::uint32_t notesBefore,
                         const BreakState& from, Emu room, bool mustPlace) {
    const Emu inside = room - cell.marginTop - cell.marginBottom;
    CellFlow flow = flowCell(blocks, leaf, notesBefore, cell.contentWidth, from, inside, mustPlace);
    if (mustPlace) { // margins higher than the page give way to the first line, the lower one first
        const Emu missing = overflowOf(flow.content, inside);
        const Emu lower = std::min(missing, cell.marginBottom);
        cell.marginBottom -= lower;
        cell.marginTop -= std::min(missing - lower, cell.marginTop);
    }
    cell.contentHeight = flow.height;
    cell.leastWidth = flow.leastWidth;
    cell.mostWidth = flow.mostWidth;
    cell.lines = flow.lines;
    cell.isDone = flow.isDone;
    cell.next = std::move(flow.next);
    cell.content = std::make_shared<const Content>(std::move(flow.content));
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
