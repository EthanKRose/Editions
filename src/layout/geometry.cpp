#include "layout/geometry.h"

#include "core/text/graphemes.h"
#include "layout/line_view.h"

#include <algorithm>
#include <limits>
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

std::optional<Geometry::LineAt> Geometry::neighbour(LineAt at, bool isNext) const {
    const auto& pages = state_.pages;
    if (isNext) {
        if (++at.line < pages[at.page]->items[at.item].fragment->lines.size())
            return at;
        at.line = 0;
        if (++at.item < pages[at.page]->items.size())
            return at;
        at.item = 0;
        while (++at.page < pages.size())
            if (!pages[at.page]->items.empty())
                return at;
        return std::nullopt;
    }
    if (at.line > 0)
        return LineAt{at.page, at.item, at.line - 1};
    while (at.item == 0) {
        if (at.page == 0)
            return std::nullopt;
        at.item = pages[--at.page]->items.size();
    }
    --at.item;
    return LineAt{at.page, at.item, pages[at.page]->items[at.item].fragment->lines.size() - 1};
}

std::optional<Geometry::LineAt> Geometry::textNeighbour(LineAt at, bool isNext) const {
    std::optional<LineAt> result = neighbour(at, isNext);
    while (result && !state_.pages[result->page]->items[result->item].fragment->content)
        result = neighbour(*result, isNext);
    return result;
}

std::optional<Geometry::LineAt> Geometry::lineOf(const Caret& caret) const {
    const std::optional<std::size_t> leaf = leafOf(caret.position.block);
    return leaf ? lineOf(*leaf, caret) : std::nullopt;
}

bool Geometry::isHidden(std::size_t leaf) const {
    const Leaf& found = state_.leaves->all[leaf];
    const bool isReached = state_.isComplete() || (!state_.reach.empty() && leaf < state_.reach.back().end);
    return found.paragraph && isReached && !lineOf(leaf, {{found.id(), 0}, Affinity::After});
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
    if (!leaf || !isHidden(*leaf))
        return caret;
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
    const auto first = std::ranges::lower_bound(state_.reach, leaf, {}, &LayoutState::Reach::end);
    for (auto page = static_cast<std::size_t>(first - state_.reach.begin()); page < state_.pages.size();
         ++page) {
        const std::vector<PlacedFragment>& items = state_.pages[page]->items;
        const auto item = std::ranges::find(items, caret.position.block,
                                            [](const PlacedFragment& each) { return each.fragment->block; });
        if (item != items.end()) {
            const Fragment& fragment = *item->fragment;
            content = fragment.content.get();
            offset = content->map.toDisplay(caret.position.offset);
            for (std::size_t i = 0; i < fragment.lines.size(); ++i) {
                const Line& next = *fragment.lines[i].line;
                if (next.begin > offset ||
                    (line && next.begin == offset && caret.affinity == Affinity::Before &&
                     LineView::isWrapped(*line, *content)))
                    return result;
                line = &next;
                result = LineAt{page, static_cast<std::size_t>(item - items.begin()), i};
            }
        }
        if (state_.reach[page].end > leaf)
            return result;
    }
    // The paragraph may go on where there are no pages yet.
    if (line && offset >= line->end &&
        !(offset == line->end && caret.affinity == Affinity::Before && LineView::isWrapped(*line, *content)))
        return std::nullopt;
    return result;
}

// ---- Questions ----

std::optional<Caret> Geometry::hitTest(std::size_t page, Point point) const {
    // The closest line with text on this page, or else the last one before it, or the next one.
    if (page >= state_.pages.size())
        return std::nullopt;
    std::optional<LineAt> closest;
    Emu distance = std::numeric_limits<Emu>::max();
    const std::vector<PlacedFragment>& items = state_.pages[page]->items;
    for (std::size_t i = 0; i < items.size(); ++i) {
        const Fragment& fragment = *items[i].fragment;
        for (std::size_t j = 0; fragment.content && j < fragment.lines.size(); ++j) {
            const Emu top = items[i].origin.y + fragment.lines[j].y;
            const Emu away =
                std::max({top - point.y, point.y - (top + fragment.lines[j].line->height), Emu{0}});
            if (away < distance || (away == distance && top <= point.y)) {
                distance = away;
                closest = LineAt{page, i, j};
            }
        }
    }
    if (!closest)
        closest = textNeighbour({page, 0, 0}, false);
    if (!closest && !items.empty())
        closest = textNeighbour({page, 0, items.front().fragment->lines.size() - 1}, true);
    if (!closest)
        return std::nullopt;
    return LineView(state_, *closest).hit(point.x);
}

std::optional<PageRect> Geometry::caretRect(const Caret& asked) const {
    const Caret caret = shown(asked);
    const std::optional<LineAt> at = lineOf(caret);
    if (!at)
        return std::nullopt;
    const LineView view(state_, *at);
    return view.caretRect(view.find(caret));
}

std::vector<PageRect> Geometry::selectionRects(const Selection& selection, std::size_t firstPage,
                                               std::size_t lastPage) const {
    Position from = selection.anchor, to = selection.head;
    std::optional<std::size_t> first = leafOf(from.block), last = leafOf(to.block);
    if (!first || !last || from == to)
        return {};
    if (*last < *first || (*first == *last && to.offset < from.offset)) {
        std::swap(from, to);
        std::swap(first, last);
    }
    if (isHidden(*first)) {
        first = shownFrom(*first, true);
        if (!first || *first > *last)
            return {};
        from = {state_.leaves->all[*first].id(), 0};
    }
    std::vector<PageRect> result;
    const auto start = std::ranges::lower_bound(state_.reach, *first, {}, &LayoutState::Reach::end);
    const auto startPage = static_cast<std::size_t>(start - state_.reach.begin());
    std::size_t leaf = *first;
    bool isInside = firstPage > startPage;
    for (std::size_t page = std::max(startPage, firstPage); page < std::min(state_.pages.size(), lastPage);
         ++page) {
        const std::vector<PlacedFragment>& items = state_.pages[page]->items;
        for (std::size_t i = 0; i < items.size(); ++i) {
            const Fragment& fragment = *items[i].fragment;
            isInside = isInside || fragment.block == from.block;
            if (!isInside)
                continue;
            while (state_.leaves->all[leaf].id() != fragment.block)
                if (++leaf > *last)
                    return result;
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
        if (state_.reach[page].end > *last)
            break;
    }
    return result;
}

Caret Geometry::moveCaret(const Caret& asked, Move move, Emu wantedX) const {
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
        return at ? LineView(state_, *at).end(move == Move::LineEnd) : caret;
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

std::optional<Caret> Geometry::endOf(std::size_t leaf, bool isLast) const {
    const Leaf& found = state_.leaves->all[leaf];
    const auto length = static_cast<std::uint32_t>((*found.paragraph)->text.size());
    const Caret end{{found.id(), isLast ? length : 0}, isLast ? Affinity::Before : Affinity::After};
    const std::optional<LineAt> at = lineOf(leaf, end);
    return at ? std::optional(LineView(state_, *at).placeOf(end)) : std::nullopt;
}

Caret Geometry::moveSideways(const Caret& caret, bool isRight) const {
    std::optional<LineAt> at = lineOf(caret);
    if (!at)
        return caret;
    const LineView line(state_, *at);
    std::size_t stop = line.find(caret).stop;
    while (isRight ? stop + 1 < line.stops() : stop > 0) {
        stop = isRight ? stop + 1 : stop - 1;
        if (line.isUsed(line.stop(stop)))
            return line.caretAt(line.stop(stop));
    }
    const bool isNext = isRight != line.isRightToLeft();
    while ((at = textNeighbour(*at, isNext))) {
        const LineView next(state_, *at);
        const bool isFromLeft = isNext != next.isRightToLeft();
        for (std::size_t i = 0; i < next.stops(); ++i) {
            const CaretStop place = next.stop(isFromLeft ? i : next.stops() - 1 - i);
            // The end of a line can be the same place as the start of the next one.
            if (next.isUsed(place) && next.caretAt(place).position != caret.position)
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
        const Caret next = view.placeOf({{caret.position.block, static_cast<std::uint32_t>(offset)},
                                         isNext ? Affinity::Before : Affinity::After});
        if (isNext ? next.position.offset > here.offset
                   : next.position.offset == offset && offset < here.offset)
            return next;
    }
    const auto leaf = shownFrom(isNext ? *found + 1 : *found - 1, isNext);
    return leaf ? endOf(*leaf, !isNext).value_or(caret) : caret;
}

Caret Geometry::moveToLine(const Caret& caret, bool isDown, Emu wantedX) const {
    const std::optional<LineAt> at = lineOf(caret);
    if (!at)
        return caret;
    for (auto line = textNeighbour(*at, isDown); line; line = textNeighbour(*line, isDown)) {
        const LineView view(state_, *line);
        // In a field that goes over several lines, the closest end can be back where the caret comes from.
        for (const Caret& next : {view.hit(wantedX), view.end(!isDown)}) {
            const std::optional<LineAt> there = lineOf(next);
            if (there && (isDown ? *there > *at : *there < *at))
                return next;
        }
    }
    return caret;
}

} // namespace de
