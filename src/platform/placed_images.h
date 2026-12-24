#pragma once

#include "core/model/anchors.h"
#include "core/model/inline.h"
#include "layout/layout_state.h"

#include <optional>
#include <vector>

namespace de {

// A picture on a page.
struct PlacedImage {
    Ref<Image> image;           // never null
    Rect rect, shown;           // all of its place, and the part that is not cut off
    std::optional<Position> at; // in the text; none if it is in what a field shows
    RegionKind region = RegionKind::Body;
    bool isRepeated = false; // see PlacedFragment
};

// All pictures of the page, in the order of its text.
std::vector<PlacedImage> placedImages(const PageLayout& page);

} // namespace de
