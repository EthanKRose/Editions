#pragma once

#include "layout/geometry.h"
#include "support/build.h"

#include <catch2/catch_message.hpp>
#include <catch2/catch_test_macros.hpp>

#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <map>
#include <optional>
#include <string>
#include <vector>

// Checks of carets that hold for any document and any shaper.
namespace de::test {

// What a question to Geometry is sure to find.
template <class T> T found(const std::optional<T>& answer) {
    REQUIRE(answer);
    return answer.value_or(T{});
}

// All places for a caret in the body: the first position at each place on the screen.
inline std::vector<Position> caretsOf(const LayoutState& state) {
    std::vector<Position> result;
    std::map<BlockId, Ref<InlineContent>> contents;
    for (const Ref<PageLayout>& page : state.pages)
        for (const PlacedFragment& item : page->items)
            if (item.fragment->content)
                contents.emplace(item.fragment->block, item.fragment->content);
    for (const Leaf& leaf : state.leaves->all) {
        if (!leaf.paragraph)
            continue;
        const auto content = contents.find(leaf.id());
        if (content == contents.end()) // hidden
            continue;
        const OffsetMap& map = content->second->map;
        for (std::uint32_t i = 0; i <= (*leaf.paragraph)->text.size(); ++i)
            if (map.toModel(map.toDisplay(i)) == i)
                result.push_back({leaf.id(), i});
    }
    return result;
}

// The caret that one key reaches again and again from `start`, that one first.
inline std::vector<Caret> walk(const Geometry& geometry, Caret start, Move move, std::size_t limit) {
    std::vector<Caret> result{start};
    while (result.size() <= limit) {
        const Caret next = geometry.moveCaret(result.back(), move);
        if (next == result.back())
            break;
        result.push_back(next);
    }
    return result;
}

// Each place has a caret on its page, a click there comes back to that place, and all are within the page's
// body from top to bottom.
inline void checkClicks(const LayoutState& state) {
    const Geometry geometry(state);
    for (const Position& position : caretsOf(state))
        for (const Affinity affinity : {Affinity::Before, Affinity::After}) {
            INFO("block " << position.block.value << " offset " << position.offset << " affinity "
                          << static_cast<int>(affinity));
            const PageRect shown = found(geometry.caretRect({position, affinity}));
            REQUIRE(shown.rect.height > 0);
            const Caret hit =
                found(geometry.hitTest(shown.page, {shown.rect.x, shown.rect.y + shown.rect.height / 2}));
            const PageRect again = found(geometry.caretRect(hit));
            // Where two texts meet, two places look the same but for the height of the text beside them.
            REQUIRE(again.page == shown.page);
            REQUIRE(again.rect.x == shown.rect.x);
            REQUIRE(again.rect.y < shown.rect.y + shown.rect.height);
            REQUIRE(shown.rect.y < again.rect.y + again.rect.height);
        }
}

// The rectangles of a selection do not lie over one another, wherever it begins and ends.
inline void checkSelections(const LayoutState& state) {
    const std::vector<Position> all = caretsOf(state);
    for (std::size_t i = 0; i < all.size(); ++i) {
        const Selection selection{all[i], all[(i * 7 + 3) % all.size()]};
        const std::vector<PageRect> rects = Geometry(state).selectionRects(selection);
        for (std::size_t j = 1; j < rects.size(); ++j) {
            INFO("from " << selection.anchor.offset << " to " << selection.head.offset);
            const Rect &a = rects[j - 1].rect, &b = rects[j].rect;
            REQUIRE((rects[j - 1].page != rects[j].page || a.y + a.height <= b.y || a.x + a.width <= b.x));
        }
    }
}

// In paragraphs of one direction, Left and Right visit each place once, from one end of the text to the
// other.
inline void checkArrows(const LayoutState& state, bool isRightToLeft) {
    const Geometry geometry(state);
    const std::vector<Position> all = caretsOf(state);
    const Move forward = isRightToLeft ? Move::Left : Move::Right;
    const Move backward = isRightToLeft ? Move::Right : Move::Left;
    // From the very end of the first line, which is not offset 0 if the text there has the other direction.
    const Caret first = walk(geometry, {all.front(), Affinity::After}, backward, all.size()).back();
    for (const bool isForward : {true, false}) {
        const Caret start = isForward ? first : walk(geometry, first, forward, all.size()).back();
        std::map<std::pair<BlockId, std::uint32_t>, int> visits;
        std::optional<PageRect> before;
        for (const Caret& caret : walk(geometry, start, isForward ? forward : backward, all.size())) {
            ++visits[{caret.position.block, caret.position.offset}];
            const PageRect shown = found(geometry.caretRect(caret));
            if (before && before->page == shown.page && before->rect.y == shown.rect.y) // on one line
                REQUIRE((isForward == isRightToLeft ? shown.rect.x <= before->rect.x
                                                    : shown.rect.x >= before->rect.x));
            before = shown;
        }
        for (const Position& position : all) {
            INFO((isForward ? "forward" : "backward")
                 << " block " << position.block.value << " offset " << position.offset);
            REQUIRE(visits[{position.block, position.offset}] == 1);
        }
        REQUIRE(visits.size() == all.size());
    }
}

} // namespace de::test
