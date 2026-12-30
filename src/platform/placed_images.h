#pragma once

#include "core/model/anchors.h"
#include "core/model/inline.h"
#include "layout/layout_state.h"

#include <optional>
#include <vector>

namespace de {

// Whether a letter that is no space has this place, as high as its line.
bool hasLetterAt(const PageLayout& page, Point at);

// A picture on a page.
struct PlacedImage {
    Ref<Image> image;           // never null
    Rect rect, shown;           // all of its place, and the part that is not cut off
    std::optional<Position> at; // in the text; none if it is in what a field shows
    RegionKind region = RegionKind::Body;
    bool isRepeated = false; // see PlacedFragment
    // The left edge of the column or cell, and the top of the paragraph: what a place counts from that is
    // relative to these. The page is laid out so if the picture is not in the line.
    Point from;

    // A layout relative to the column and the paragraph that shows the picture with this corner on the same
    // page: for one that is dragged there, or for the place that it has when it leaves its line. Layout keeps
    // it on the page, and beside its paragraph in a cell.
    Point offsetOf(Point corner) const { return {corner.x - from.x, corner.y - from.y}; }
};

// All pictures of the page, from the lowest one to the front (docs/SPEC.md 7.6): those behind the text, those
// in its lines, and the others beside and in front of it.
std::vector<PlacedImage> placedImages(const PageLayout& page);

// The one that shows at this place, or null; of several, the one in front. One behind the text only shows
// where there are no letters. `isMeant` says which ones count.
template <class IsMeant>
std::optional<PlacedImage> imageAt(const PageLayout& page, Point at, const IsMeant& isMeant) {
    std::vector<PlacedImage> all = placedImages(page);
    for (auto each = all.rbegin(); each != all.rend(); ++each) {
        const Rect& shown = each->shown;
        const bool isBehind = each->image->layout && each->image->layout->wrap == WrapMode::Behind;
        if (at.x >= shown.x && at.x < shown.x + shown.width && at.y >= shown.y &&
            at.y < shown.y + shown.height && isMeant(*each) && !(isBehind && hasLetterAt(page, at)))
            return std::move(*each);
    }
    return {};
}

} // namespace de
