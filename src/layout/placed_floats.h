#pragma once

#include "layout/floats.h"
#include "layout/layout_state.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <set>
#include <utility>
#include <variant>
#include <vector>

namespace de {

// The float of this item, which is one of the content of the paragraph, at its place in the frame.
PlacedFloat floatAt(const InlineContent& content, const InlineItem& item, BlockId block,
                    const FloatFrame& frame);

// Calls `take(item)` for each float whose place in the text is from `begin` up to but not including `end`.
template <class Take>
void forFloats(const InlineContent& content, std::uint32_t begin, std::uint32_t end, const Take& take) {
    for (auto item = std::ranges::lower_bound(content.items, begin, {}, &InlineItem::offset);
         item != content.items.end() && item->offset < end; ++item)
        if (item->kind == InlineItem::Kind::Image && isFloat(std::get<Ref<Image>>(item->object)))
            take(*item);
}

// Moves it so that it is on the page.
void keepOnPage(PlacedFloat& placed, const PageLayout& page);

// All floats of a page from the lowest one to the front (docs/SPEC.md 7.6). Those up to but not including
// `firstInFront` are behind the text. Of those with the same order, the later one in the text is in front.
struct FloatStack {
    std::vector<const PlacedFloat*> all; // of the page, which must outlive it
    std::size_t firstInFront = 0;
};
FloatStack stackOf(const PageLayout& page);

// The floats that take room on the page that is being filled. Each stays where it was put, also if its
// paragraph moves, and if that goes to the next page: that is told by Checkpoint::floats. So layout ends.
//
// If a new one covers something that is on the page already, the page begins again with that float in its
// place from the start: once for each float, and no more than mostRestarts times for a page.
class PageFloats {
public:
    static constexpr int mostRestarts = 16;
    // Of those that take room on one page, to bound the time. More are put over the text.
    static constexpr std::size_t most = 200;

    // Begins a page, whose regions are known. `before`: those with places from here on that earlier pages
    // have, with the leaves of these.
    void begin(const PageLayout& page, std::vector<std::pair<std::size_t, FloatId>> before);

    // Whether this one has its place, here or on an earlier page.
    bool has(const FloatId& id) const { return ids_.contains(id); }
    bool isFull() const { return floats_.size() >= most; }
    // In the coordinates of the page. `column`: only its left edge and width count.
    FloatFrame frame(const Rect& column, Emu paragraph) const;
    void add(PlacedFloat placed, std::size_t leaf);

    // What is kept free on the page of floats that end below this point, seen from there.
    std::vector<Exclusion> seenFrom(Point corner) const;

    // Those that were added since the last call of accept() or restart().
    std::vector<Exclusion> added() const;
    void accept() { seen_ = floats_.size(); }
    bool canRestart() const { return restarts_ < mostRestarts; }
    // Forgets all but those that made the page begin again, of which this new one is another.
    void restart(std::size_t added);

    // Puts them on the page.
    void putOn(PageLayout& page) const;
    // Those here or before whose places are at this offset of the leaf, or behind it.
    std::vector<FloatId> from(std::size_t leaf, std::uint32_t offset) const;

private:
    struct Entry {
        PlacedFloat placed;
        std::size_t leaf = 0;
        bool isPinned = false; // it made the page begin again
    };
    Rect page_, body_;
    std::vector<Entry> floats_;
    std::vector<std::pair<std::size_t, FloatId>> before_;
    std::set<FloatId> ids_;
    std::size_t seen_ = 0;
    int restarts_ = 0;
};

} // namespace de
