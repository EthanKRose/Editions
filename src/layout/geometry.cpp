#include "layout/geometry.h"

#include "core/text/graphemes.h"
#include "layout/line_view.h"

#include <algorithm>
#include <string>
#include <utility>

namespace de {

// ---- Finding lines ----

std::optional<std::size_t> Geometry::leafOf(BlockId block) const {
    const auto found = std::ranges::find(state_.leaves->all, block, &Leaf::id);
    if (found == state_.leaves->all.end() || !found->paragraph)
        return std::nullopt;
    return static_cast<std::size_t>(found - state_.leaves->all.begin());
}

std::size_t Geometry::firstPageOf(std::size_t leaf) const {
    // A row that begins on a page may end on a later one.
    const auto first =
        std::ranges::lower_bound(state_.reach, state_.leaves->unitOf(leaf), {}, &LayoutState::Reach::end);
    return static_cast<std::size_t>(first - state_.reach.begin());
}

namespace {

// The next part of a block on the page from this index on, forwards or backwards: it has one in each column
// that it goes through. An index past the end if there is none.
std::size_t partOf(const PageLayout& page, BlockId block, std::size_t from, bool isNext) {
    for (; from < page.items.size(); from = isNext ? from + 1 : from - 1) // one before the first is past it
        if (page.items[from].fragment->block == block && !page.items[from].isRepeated)
            break;
    return from;
}

} // namespace

std::optional<Geometry::LineAt> Geometry::textNeighbour(LineAt at, bool isNext) const {
    const auto& pages = state_.pages;
    const Fragment& fragment = *pages[at.page]->items[at.item].fragment;
    if (isNext ? at.line + 1 < fragment.lines.size() : at.line > 0)
        return LineAt{at.page, at.item, isNext ? at.line + 1 : at.line - 1};
    const std::optional<std::size_t> leaf = leafOf(fragment.block);
    if (!leaf)
        return std::nullopt;
    // The rest of the paragraph can be in another column or on another page, with cells beside it in between.
    const auto rest = [&](std::size_t page, std::size_t from) -> std::optional<LineAt> {
        const std::vector<PlacedFragment>& items = pages[page]->items;
        const std::size_t part = partOf(*pages[page], fragment.block, from, isNext);
        if (part >= items.size())
            return std::nullopt;
        return LineAt{page, part, isNext ? 0 : items[part].fragment->lines.size() - 1};
    };
    if (const auto here = rest(at.page, isNext ? at.item + 1 : at.item - 1))
        return here;
    const std::size_t unit = state_.leaves->unitOf(*leaf), last = state_.leaves->lastUnitOf(*leaf);
    while (isNext ? state_.reach[at.page].end <= last && at.page + 1 < pages.size()
                  : at.page > 0 && state_.reach[at.page - 1].end >= unit) {
        at.page = isNext ? at.page + 1 : at.page - 1;
        if (const auto there = rest(at.page, isNext ? 0 : pages[at.page]->items.size() - 1))
            return there;
    }
    const auto beside = shownFrom(isNext ? *leaf + 1 : *leaf - 1, isNext);
    return beside ? endLineOf(*beside, !isNext) : std::nullopt;
}

std::optional<Geometry::LineAt> Geometry::lineOf(const Caret& caret) const {
    const std::optional<std::size_t> leaf = leafOf(caret.position.block);
    return leaf ? lineOf(*leaf, caret) : std::nullopt;
}

bool Geometry::isHidden(std::size_t leaf) const {
    const Leaf& found = state_.leaves->all[leaf];
    return found.paragraph && state_.hasAllOf(leaf) && !lineOf(leaf, {{found.id(), 0}, Affinity::After});
}

std::optional<std::size_t> Geometry::shownFrom(std::size_t leaf, bool isNext) const {
    const std::vector<Leaf>& leaves = state_.leaves->all;
    while (leaf < leaves.size()) { // one before the first is behind the last
        if (leaves[leaf].paragraph && !isHidden(leaf))
            return leaf;
        leaf = isNext ? leaf + 1 : leaf - 1;
    }
    return std::nullopt;
}

Caret Geometry::shown(const Caret& caret) const {
    const std::optional<std::size_t> leaf = leafOf(caret.position.block);
    if (!leaf)
        return caret;
    if (!isHidden(*leaf)) {
        const std::optional<LineAt> at = lineOf(*leaf, caret);
        if (!at)
            return caret;
        const Fragment& fragment = *state_.pages[at->page]->items[at->item].fragment;
        const InlineContent& content = *fragment.content;
        const Line& line = *fragment.lines[at->line].line;
        const auto isHere = [&](const Caret& each) {
            const std::uint32_t offset = content.map.toDisplay(each.position.offset);
            return offset < line.end || (offset == line.end && (LineView::isWrapped(line, content)
                                                                    ? each.affinity == Affinity::Before
                                                                    : LineView::isLast(line, content)));
        };
        if (isHere(caret))
            return caret;
        const Caret end = LineView(state_, *at).end(true);
        if (isHere(end))
            return end;
        // The line is in a field that goes on behind it: before that.
        const auto field = std::ranges::upper_bound(content.fields, line.begin, {}, &InlineField::end);
        return field == content.fields.end() ? end
                                             : Caret{{caret.position.block, field->model}, Affinity::After};
    }
    for (const bool isNext : {false, true})
        if (const auto closest = shownFrom(*leaf, isNext))
            if (const auto place = endOf(*closest, !isNext))
                return *place;
    return caret;
}

std::optional<Geometry::LineAt> Geometry::lineOf(std::size_t leaf, const Caret& caret) const {
    // The last line that begins at the offset or before it.
    std::optional<LineAt> result;
    std::uint32_t offset = 0;
    const InlineContent* content = nullptr;
    const Line* line = nullptr;
    const std::size_t last = state_.leaves->lastUnitOf(leaf);
    for (std::size_t page = firstPageOf(leaf); page < state_.pages.size(); ++page) {
        const PageLayout& there = *state_.pages[page];
        for (std::size_t item = partOf(there, caret.position.block, 0, true); item < there.items.size();
             item = there.columns.size() > 1 ? partOf(there, caret.position.block, item + 1, true)
                                             : there.items.size()) {
            const Fragment& fragment = *there.items[item].fragment;
            content = fragment.content.get();
            offset = content->map.toDisplay(caret.position.offset);
            for (std::size_t i = 0; i < fragment.lines.size(); ++i) {
                const Line& next = *fragment.lines[i].line;
                if (next.begin > offset ||
                    (line && next.begin == offset && caret.affinity == Affinity::Before &&
                     LineView::isWrapped(*line, *content)))
                    return result;
                line = &next;
                result = LineAt{page, item, i};
            }
        }
        if (state_.reach[page].end > last)
            return result;
    }
    // The paragraph may go on where there are no pages yet.
    if (line && !LineView::isLast(*line, *content) && offset >= line->end &&
        !(offset == line->end && caret.affinity == Affinity::Before && LineView::isWrapped(*line, *content)))
        return std::nullopt;
    return result;
}

// ---- Questions ----

namespace {

// Where that is on this page, if something of it is above `end`.
std::optional<PageRect> shownPart(PageRect rect, std::size_t page, Emu end) {
    if (rect.rect.y >= end)
        return std::nullopt;
    rect.page = page;
    rect.rect.height = std::min(rect.rect.height, end - rect.rect.y);
    return rect;
}

} // namespace

std::optional<PageRect> Geometry::caretRect(const Caret& asked, std::size_t nearPage) const {
    if (const std::optional<Alone> alone = aloneWith(asked.position.block, nearPage, true)) {
        const Geometry part(alone->state);
        const std::optional<LineAt> at = part.lineOf(part.shown(asked));
        std::optional<PageRect> result = part.caretRect(asked);
        if (!at || !result)
            return std::nullopt;
        // Small text can be below the end although the top of its line shows.
        const PlacedFragment& item = alone->state.pages[at->page]->items[at->item];
        if (result->rect.y >= alone->end)
            result->rect.y = item.origin.y + item.fragment->lines[at->line].y;
        return shownPart(*result, alone->pages[at->page], alone->end);
    }
    const Caret caret = shown(asked);
    const std::optional<LineAt> at = lineOf(caret);
    if (!at)
        return std::nullopt;
    const LineView view(state_, *at);
    return view.caretRect(view.find(caret));
}

std::vector<PageRect> Geometry::selectionRects(const Selection& selection, std::size_t firstPage,
                                               std::size_t lastPage, std::size_t nearPage) const {
    if (const std::optional<Alone> alone = aloneWith(selection.anchor.block, nearPage, true)) {
        std::vector<PageRect> shown;
        for (const PageRect& each : Geometry(alone->state).selectionRects(selection))
            if (const std::size_t at = alone->pages[each.page]; at >= firstPage && at < lastPage)
                if (const auto rect = shownPart(each, at, alone->end))
                    shown.push_back(*rect);
        return shown;
    }
    Position from = selection.anchor, to = selection.head;
    std::optional<std::size_t> first = leafOf(from.block), last = leafOf(to.block);
    if (!first || !last || from == to)
        return {};
    if (*last < *first || (*first == *last && to.offset < from.offset)) {
        std::swap(from, to);
        std::swap(first, last);
    }
    const LeafRow *firstRow = state_.leaves->rowOf(*first), *lastRow = state_.leaves->rowOf(*last);
    if (firstRow && lastRow && firstRow->table == lastRow->table)
        if (const std::optional<SelectedCells> cells = selectedCells(state_.document, selection))
            return cellRects(*cells, firstRow->table, firstPage, lastPage);
    if (isHidden(*first)) {
        first = shownFrom(*first, true);
        if (!first || *first > *last)
            return {};
        from = {state_.leaves->all[*first].id(), 0};
    }
    std::vector<PageRect> result;
    const std::size_t lastUnit = std::max(*last, state_.leaves->mergedUnitsOf(*last).second);
    for (std::size_t page = std::max(firstPageOf(*first), firstPage);
         page < std::min(state_.pages.size(), lastPage); ++page) {
        const std::vector<PlacedFragment>& items = state_.pages[page]->items;
        // Those in a column are in their order, from the first cell on that goes on there. The next one can
        // go on in all cells of a row.
        std::size_t leaf = page > 0 ? state_.leaves->mergedUnitsOf(state_.reach[page - 1].end).first : 0;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const Fragment& fragment = *items[i].fragment;
            if (items[i].region != RegionKind::Body) // these are behind the body
                break;
            if (i > 0 && items[i].inColumn != items[i - 1].inColumn)
                leaf = state_.leaves->mergedUnitsOf(std::min(leaf, *last)).first;
            if (items[i].isRepeated)
                continue;
            while (leaf <= *last && state_.leaves->all[leaf].id() != fragment.block)
                ++leaf;
            if (leaf < *first || leaf > *last)
                continue;
            if (!fragment.content) {
                const Line& box = *fragment.lines.front().line;
                result.push_back(
                    {page,
                     {items[i].origin.x + box.parts.front().x, items[i].origin.y + fragment.lines.front().y,
                      box.parts.front().width, box.height}});
                continue;
            }
            const OffsetMap& map = fragment.content->map;
            const std::uint32_t begin = leaf == *first ? map.toDisplay(from.offset) : 0;
            const std::uint32_t end = leaf == *last
                                          ? map.toDisplay(to.offset)
                                          : static_cast<std::uint32_t>(fragment.content->text.size());
            for (std::size_t line = 0; line < fragment.lines.size(); ++line)
                if (fragment.lines[line].line->end >= begin && fragment.lines[line].line->begin <= end)
                    LineView(state_, {page, i, line}).select(begin, end, leaf < *last, result);
        }
        if (state_.reach[page].end > lastUnit)
            break;
    }
    return result;
}

Caret Geometry::moveCaret(const Caret& asked, Move move, Emu wantedX, std::size_t nearPage) const {
    if (const std::optional<Alone> alone = aloneWith(asked.position.block, nearPage, false))
        return Geometry(alone->state).moveCaret(asked, move, wantedX);
    const Caret caret = shown(asked);
    const std::optional<LineAt> at = lineOf(caret);
    switch (move) {
    case Move::Left:
    case Move::Right:
        return moveSideways(caret, move == Move::Right);
    case Move::WordLeft:
    case Move::WordRight:
        return moveByWord(caret, move == Move::WordRight);
    case Move::Up:
    case Move::Down:
        return moveToLine(caret, move == Move::Down, wantedX);
    case Move::LineStart:
    case Move::LineEnd:
        return at ? shown(LineView(state_, *at).end(move == Move::LineEnd)) : caret;
    case Move::DocumentStart:
    case Move::DocumentEnd: {
        const bool isStart = move == Move::DocumentStart;
        const auto end = shownFrom(isStart ? 0 : state_.leaves->all.size() - 1, isStart);
        return end ? endOf(*end, !isStart).value_or(caret) : caret;
    }
    }
    return caret;
}

// ---- Moving ----

namespace {

Caret endOfParagraph(const Paragraph& paragraph, bool isLast) {
    return {{paragraph.id, isLast ? static_cast<std::uint32_t>(paragraph.text.size()) : 0},
            isLast ? Affinity::Before : Affinity::After};
}

} // namespace

std::optional<Geometry::LineAt> Geometry::endLineOf(std::size_t leaf, bool isLast) const {
    return lineOf(leaf, endOfParagraph(**state_.leaves->all[leaf].paragraph, isLast));
}

std::optional<Caret> Geometry::endOf(std::size_t leaf, bool isLast) const {
    const std::optional<LineAt> at = endLineOf(leaf, isLast);
    if (!at)
        return std::nullopt;
    return shown(LineView(state_, *at).placeOf(endOfParagraph(**state_.leaves->all[leaf].paragraph, isLast)));
}

Caret Geometry::moveSideways(const Caret& caret, bool isRight) const {
    std::optional<LineAt> at = lineOf(caret);
    if (!at)
        return caret;
    const LineView line(state_, *at);
    std::size_t stop = line.find(caret).stop;
    while (isRight ? stop + 1 < line.stops() : stop > 0) {
        stop = isRight ? stop + 1 : stop - 1;
        if (const Caret next = line.caretAt(line.stop(stop)); line.isUsed(line.stop(stop)) && isShown(next))
            return next;
    }
    const bool isNext = isRight != line.isRightToLeft();
    while ((at = textNeighbour(*at, isNext))) {
        const LineView next(state_, *at);
        const bool isFromLeft = isNext != next.isRightToLeft();
        for (std::size_t i = 0; i < next.stops(); ++i) {
            const CaretStop place = next.stop(isFromLeft ? i : next.stops() - 1 - i);
            // The end of a line can be the same place as the start of the next one.
            if (next.isUsed(place) && next.caretAt(place).position != caret.position &&
                isShown(next.caretAt(place)))
                return next.caretAt(place);
        }
    }
    return caret;
}

Caret Geometry::moveByWord(const Caret& caret, bool isRight) const {
    const std::optional<LineAt> at = lineOf(caret);
    const std::optional<std::size_t> found = leafOf(caret.position.block);
    if (!at || !found)
        return caret;
    const LineView view(state_, *at);
    const std::vector<Leaf>& leaves = state_.leaves->all;
    const std::u16string& text = (*leaves[*found].paragraph)->text;
    const bool isNext = isRight != view.isRightToLeft();
    const Position here = view.placeOf(caret).position;
    // Hidden words have no place of their own, so they are passed with the next one. Behind the end of a word
    // there may be hidden text, but a word does not start in it.
    for (std::size_t offset = caret.position.offset; isNext ? offset < text.size() : offset > 0;) {
        offset = isNext ? nextWord(text, offset) : prevWord(text, offset);
        const Caret next = shown(view.placeOf({{caret.position.block, static_cast<std::uint32_t>(offset)},
                                               isNext ? Affinity::Before : Affinity::After}));
        if (isNext ? next.position.offset > here.offset
                   : next.position.offset == offset && offset < here.offset)
            return next;
    }
    const auto leaf = shownFrom(isNext ? *found + 1 : *found - 1, isNext);
    return leaf ? endOf(*leaf, !isNext).value_or(caret) : caret;
}

} // namespace de
