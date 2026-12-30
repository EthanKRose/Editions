// The part of TableFlow that puts the text of a cell, or of a note, header or footer, below one another.

#include "layout/inline_content_cache.h"
#include "layout/paragraph_stack.h"
#include "layout/placed_floats.h"
#include "layout/table_flow.h"

#include <algorithm>
#include <iterator>
#include <memory>
#include <optional>
#include <set>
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

// The floats of a cell, or of a note, header or footer, that take room, while its text gets its places.
class TableFlow::CellFloats {
public:
    CellFloats(Emu width, const StoryPage* page) : width_(width), page_(page) {}

    bool isOnPage() const { return page_ != nullptr; }
    FloatFrame frame(Emu paragraph) const {
        const Rect cell{0, 0, width_, 0};
        return page_ ? FloatFrame{page_->page, page_->margins, cell, paragraph}
                     : FloatFrame{cell, cell, cell, paragraph, true};
    }
    LineRoom roomFrom(Emu top, Emu end) const { return {exclusions_, top, end}; }
    bool isBeside(Emu top) const {
        return std::ranges::any_of(
            exclusions_, [top](const Exclusion& each) { return each.rect.y + each.rect.height > top; });
    }

    const PlacedFloat* find(const FloatId& id) const {
        const auto found = std::ranges::find(floats_, id, &PlacedFloat::id);
        return found == floats_.end() ? nullptr : &*found;
    }
    // Whether this one still needs a place that takes room.
    bool isNew(const InlineItem& item, BlockId block) const {
        return floats_.size() < PageFloats::most && takesRoom(*std::get<Ref<Image>>(item.object)) &&
               !find({block, item.offset});
    }
    // `end`: that of the room for the cell, which gets no higher for it.
    void add(PlacedFloat placed, Emu end) {
        exclusions_.push_back(exclusionOf(*placed.image, placed.rect));
        height_ = std::max(height_, std::min(placed.rect.y + placed.rect.height, end));
        floats_.push_back(std::move(placed));
    }
    // Lets the text go through the last one.
    void letThrough() { exclusions_.pop_back(); }
    Emu height() const { return height_; }

    // As for a page: if the last one, in a header or footer, is over text above its paragraph, all begins
    // again with it in its place.
    bool mustRestart(Emu paragraph) {
        const LineRoom last{{exclusions_.back()}, 0, 0};
        if (!page_ || restarts_ == PageFloats::mostRestarts || !last.below(0, paragraph, 0, width_))
            return false;
        ++restarts_;
        PlacedFloat kept = std::move(floats_.back());
        floats_.resize(pinned_);
        exclusions_.resize(pinned_);
        add(std::move(kept), 0);
        ++pinned_;
        return isRestarted_ = true;
    }
    bool isRestarted() const { return isRestarted_; }
    void restart() { isRestarted_ = false; }

private:
    Emu width_;
    const StoryPage* page_;
    std::vector<PlacedFloat> floats_;
    std::vector<Exclusion> exclusions_; // of them, but for those that text goes through
    Emu height_ = 0;
    std::size_t pinned_ = 0; // so many of the first ones stay
    int restarts_ = 0;
    bool isRestarted_ = false;
};

// The lines of a paragraph in a cell from a place on.
struct TableFlow::CellLines {
    const Leaf* leaf = nullptr;
    Emu width = 0, y = 0;
    Emu border = 0; // below the last one
    std::uint32_t notesBefore = 0;
    std::size_t forced = 0;                // so many are placed in any case
    std::uint32_t from = 0;                // that the lines are counted from where no float is
    Flow plain, flow;                      // the lines there, and those at hand
    std::size_t first = 0;                 // of `flow`
    std::optional<std::uint32_t> end = {}; // a line that begins here goes to the next page, as its float does

    Emu endOf(std::size_t line, Emu top) const {
        const std::vector<Ref<Line>>& lines = flow.layout->lines;
        return top + lines[line]->above + lines[line]->height + (line + 1 == lines.size() ? border : 0);
    }
    // Where the text goes on that a line of `flow` begins with: a line of `plain` if there is one.
    BreakState placeOf(std::size_t block, std::size_t line) const {
        BreakState result{static_cast<std::uint32_t>(block), static_cast<std::uint32_t>(line), {}, from};
        if (flow.layout == plain.layout)
            return result;
        const std::uint32_t offset = flow.layout->lines[line]->begin;
        const std::vector<Ref<Line>>& lines = plain.layout->lines;
        const auto found = std::ranges::lower_bound(lines, offset, {}, &Line::begin);
        const bool isThere = found != lines.end() && (*found)->begin == offset;
        result.line = isThere ? static_cast<std::uint32_t>(found - lines.begin()) : 0;
        result.from = isThere ? from : offset;
        return result;
    }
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
                                        Emu width, const BreakState& from, Emu room, bool mustPlace,
                                        CellFloats& floats) {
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
    const auto stop = [&result](BreakState next) {
        result.isDone = false;
        result.next = std::move(next);
    };
    const auto rowAt = [](std::size_t index, std::vector<BreakState> cells) {
        return BreakState{static_cast<std::uint32_t>(index), 0, std::move(cells)};
    };
    bool isCut = false; // the last paragraph goes on on the next page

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
                stop(rowAt(i, std::move(inside.cells)));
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
                stop(rowAt(i, std::move(rows->next->cells)));
            else
                i = shownFrom(i);
            continue;
        }

        flows.push_back(cache_.get(state_.document, state_.derived, state_.leaves->all[unit.leaf], width,
                                   notesBefore, inside.from));
        Flow& flow = flows.back();
        const Ref<ParagraphLayout> plain = flow.layout;
        const std::size_t next = shownFrom(i + 1);
        const bool isOpen = next < units.size() && isJoined(i, next);
        StackedLines part{&flow, std::min<std::size_t>(inside.line, plain->lines.size() - 1), 0, y + below,
                          isOpen};
        const bool isNew = part.first == 0 && inside.from == 0;
        const std::uint32_t fromOffset = inside.from;
        inside = {};
        if (above)
            part.y += gapBetween(*above, *flow.props, !stack.empty() && stack.back().isJoined);
        else if (isNew) {
            const Emu line = isInBox ? 0 : roomOf(flow.props->borderTop.value_or(Border()));
            const Emu space = isStart ? spaceBetween(nullptr, *flow.props) : 0;
            part.y += line;
            part.y +=
                isForced ? std::clamp<Emu>(room - part.y - plain->lines.front()->height, 0, space) : space;
        }
        y = part.y;
        CellLines lines;
        lines.leaf = &state_.leaves->all[unit.leaf];
        lines.width = width;
        lines.y = y;
        lines.border = isOpen ? 0 : roomOf(flow.props->borderBottom.value_or(Border()));
        lines.notesBefore = notesBefore;
        lines.forced = isForced ? 1 : 0;
        lines.from = fromOffset;
        lines.plain = lines.flow = flow;
        lines.first = part.first;
        findFloats(lines, floats, room);
        if (floats.isRestarted())
            return {};
        flow = lines.flow;
        part.first = lines.first;
        const std::vector<Ref<Line>>& all = flow.layout->lines;
        for (std::size_t line = part.first; line < all.size(); ++line) {
            if ((lines.endOf(line, y) > room && part.count >= lines.forced) ||
                lines.end == all[line]->begin) {
                stop(lines.placeOf(i, line));
                isCut = part.count > 0;
                break;
            }
            y += all[line]->above + all[line]->height;
            ++part.count;
            ++result.lines;
        }
        if (part.count > 0) {
            const BlockId block = lines.leaf->id();
            if (flow.content && !flow.content->items.empty())
                forFloats(*flow.content, all[part.first]->begin, all[part.first + part.count - 1]->end,
                          [&](const InlineItem& item) {
                              const PlacedFloat* known = floats.find({block, item.offset});
                              result.content.floats.push_back(
                                  known ? *known : floatAt(*flow.content, item, block, floats.frame(part.y)));
                          });
            placed.push_back({result.content.items.size(), block});
            result.content.items.push_back({{0, part.y}, nullptr, width});
            stack.push_back(part);
            above = flow.props;
            below = 0;
        }
        if (result.isDone)
            i = next;
    }

    if (result.content.floats.empty() && std::ranges::all_of(stack, [](const StackedLines& part) {
            return part.flow && !hasBox(*part.flow->props);
        })) {
        result.leastWidth = 0;
        result.mostWidth = maxLength;
        for (const Flow& flow : flows) {
            result.leastWidth = std::max(result.leastWidth, flow.layout->leastWidth);
            result.mostWidth = std::min(result.mostWidth, flow.layout->mostWidth);
        }
    }
    const std::vector<std::optional<ParagraphBox>> boxes =
        boxesOf(stack, width, isInBox || from.from > 0 || from.line > 0, isCut);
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
    if (!floats.isOnPage())
        result.height = std::max(result.height, floats.height());
    return result;
}

// Float by float: each can move the lines that the next ones belong to. One that does not fit in the room
// goes to the next page with its line, and so does one that leaves the line no room. If that is no help, as
// nothing is above them, text goes through the float.
// shortcut: each float breaks its paragraph again from the first line that is here on, all in the one step of
// the row: 0.9 s for 60,000 letters with 150 floats in a cell. Rows would need steps of their own.
void TableFlow::findFloats(CellLines& lines, CellFloats& floats, Emu room) {
    const Flow& plain = lines.plain;
    if (!plain.content || (plain.content->items.empty() && !floats.isBeside(lines.y)))
        return;
    const BlockId block = lines.leaf->id();
    const std::uint32_t begin = lines.first > 0 ? plain.layout->lines[lines.first]->begin : lines.from;
    const auto standBeside = [&] {
        if (!floats.isBeside(lines.y))
            return;
        lines.flow = cache_.around(state_.document, state_.derived, *lines.leaf, lines.width,
                                   lines.notesBefore, begin, floats.roomFrom(lines.y, room));
        lines.first = 0;
    };
    // The end of the line with this offset, and how many come before it.
    const auto lineWith = [&](std::uint32_t offset) {
        Emu y = lines.y;
        std::size_t line = lines.first;
        const std::vector<Ref<Line>>& all = lines.flow.layout->lines;
        while (line + 1 < all.size() && all[line]->end <= offset) {
            y += all[line]->above + all[line]->height;
            ++line;
        }
        return std::pair(lines.endOf(line, y), line - lines.first);
    };
    // The next one without a place, if its line fits.
    const auto next = [&]() -> const InlineItem* {
        const InlineItem* result = nullptr;
        const std::vector<Ref<Line>>& all = lines.flow.layout->lines;
        forFloats(*plain.content, begin, all.back()->end, [&](const InlineItem& item) {
            if (!result && floats.isNew(item, block))
                result = &item;
        });
        if (!result)
            return nullptr;
        const auto [end, before] = lineWith(result->offset);
        return end <= room || before < lines.forced ? result : nullptr;
    };
    standBeside();
    while (const InlineItem* item = next()) {
        const PlacedFloat found = floatAt(*plain.content, *item, block, floats.frame(lines.y));
        const std::size_t before = lineWith(item->offset).second;
        const std::uint32_t start = lines.flow.layout->lines[lines.first + before]->begin;
        const bool isForced = before < lines.forced, mustStand = isForced || floats.isOnPage();
        if (!mustStand && found.rect.y + found.rect.height > room) {
            lines.end = start;
            return;
        }
        const CellLines oldLines = lines;
        const CellFloats oldFloats = floats;
        floats.add(found, room);
        if (floats.mustRestart(lines.y))
            return;
        standBeside();
        if (mustStand && !isForced)
            continue;
        const auto [end, now] = lineWith(item->offset);
        if (end <= room) {
            lines.forced = isForced ? std::max(lines.forced, now + 1) : lines.forced;
            continue;
        }
        lines = oldLines;
        if (isForced) {
            floats.letThrough();
            continue;
        }
        floats = oldFloats;
        lines.end = start;
        return;
    }
}

PlacedRows TableFlow::story(const BlockList& blocks, Emu width, const BreakState& from, Emu room,
                            bool mustPlace, const StoryPage* page) {
    CellFloats floats(width, page);
    CellFlow flow = flowCell(blocks, 0, 0, width, from, room, mustPlace, floats);
    while (floats.isRestarted()) {
        floats.restart();
        flow = flowCell(blocks, 0, 0, width, from, room, mustPlace, floats);
    }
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

void TableFlow::flowInto(RowCell& cell, const BlockList& blocks, std::size_t leaf, std::uint32_t notesBefore,
                         const BreakState& from, Emu room, bool mustPlace) {
    const Emu inside = room - cell.marginTop - cell.marginBottom;
    CellFloats floats(cell.contentWidth, nullptr);
    CellFlow flow = flowCell(blocks, leaf, notesBefore, cell.contentWidth, from, inside, mustPlace, floats);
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

} // namespace de
