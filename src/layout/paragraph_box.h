#pragma once

#include "core/base/units.h"
#include "core/model/properties.h"
#include "layout/region.h"

namespace de {

// The borders and the shading of a paragraph on one page. Neighbours with the same borders and indents share
// one box: the space between them is inside, and `borderBetween` is all that is drawn there. A box goes on
// over the end of a page, where it stays open. Each fragment holds the part of the box from its own top edge
// to that of the next.
struct ParagraphBox {
    // Up to the outer edges of the borders, from the left edge of the region and the top of the fragment. All
    // of it is shaded.
    Rect rect;
    Border top = {}, bottom = {}, left = {}, right = {}; // inside of `rect`; no style where there is none
    bool goesOn = false; // from the paragraph above, so `top` is a line within
    bool operator==(const ParagraphBox&) const = default;
};

// Whether borders or shading of a paragraph with these resolved properties can show.
bool hasBox(const ParagraphProps& props);

// Whether two neighbours in a region of this width share one box. How far a first line is indented to the end
// does not count.
bool isOneBox(const ParagraphProps& above, const ParagraphProps& below, Emu width);

// The left and right side of the box in a region of this width; the rest of it is empty.
ParagraphBox sidesOf(const ParagraphProps& props, Emu width);

// How thick a border is, with the gaps between its lines, and how much room it takes with the space to the
// text. Nothing without a style. Limited to what Word takes: a quarter of a point to 12 points for a line,
// and up to 31 points of space.
Emu lineWidth(const Border& border); // of each line and each gap
int lineCount(const Border& border);
Emu thicknessOf(const Border& border);
Emu roomOf(const Border& border);

} // namespace de
