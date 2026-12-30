#pragma once

#include "core/base/units.h"
#include "core/model/inline.h"
#include "layout/region.h"

#include <optional>
#include <vector>

// Pictures that stand beside the text, called floats here (docs/SPEC.md 7.6): where they go, and what room
// they leave.
namespace de {

// The narrowest part of a line beside a float that text is put in.
inline constexpr Emu leastSlot = fromPoints(72);

// Whether the picture is no part of its line. Of the null picture not.
inline bool isFloat(const Ref<Image>& image) { return image && image->layout; }
// Its place and wrapping; those of a new one if it is in its line.
const FloatLayout& layoutOf(const Image& image);
// Whether text keeps out of its way. It must be a float.
bool takesRoom(const Image& image);

// What the position of a float counts from. All are in one system of coordinates, that of the result.
struct FloatFrame {
    Rect page, margins; // the margins of the page; both are the cell for a float in a cell
    Rect column;        // only left edge and width
    Emu paragraph = 0;  // the top of the first line of the paragraph on this page
    // It has no height yet, so nothing counts from its lower end. Text that is there already cannot make room
    // any more, so a float that takes room is not above its paragraph.
    bool isCell = false;
};

// Where the float goes: moved up or sideways, so that it stays on the page or between the sides of the cell.
// One larger than the page begins at its corner. Rules, where SPEC 7.6 leaves a choice:
// - An inner side of the page is the left one, so that a page does not depend on its number.
// - A place that counts from the line or the character counts from the paragraph or the column.
Rect floatRect(const Image& image, const FloatFrame& frame);

// What a float keeps free of text, in a region or on a page.
struct Exclusion {
    Rect rect; // with the distance to the text
    WrapSide side = WrapSide::Both;
    bool isAcross = false; // no text stands beside it
    bool operator==(const Exclusion&) const = default;
};
Exclusion exclusionOf(const Image& image, const Rect& rect); // of a float with this place, which takes room

// The room for the lines of a paragraph, from the left edge of its region.
struct LineRoom {
    std::vector<Exclusion> exclusions;
    Emu top = 0;   // of the first line
    Emu limit = 0; // where the region ends: hardly any lines are needed below it

    // A part of a line that text can stand in.
    struct Slot {
        Emu left = 0, right = 0;
        bool isCut = false; // by a float
        bool operator==(const Slot&) const = default;
    };
    // What is free of a line with this place and height that would go from `left` to `right`, from left to
    // right. All of it, however narrow, if no float is there. Else nothing narrower than leastSlot.
    std::vector<Slot> slotsAt(Emu y, Emu height, Emu left, Emu right) const;
    // Where the first of the floats ends that such a line touches; none: it touches none.
    std::optional<Emu> below(Emu y, Emu height, Emu left, Emu right) const;
};

} // namespace de
