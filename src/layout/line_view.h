#pragma once

#include "layout/geometry.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace de {

// What a caret goes around in one step: a cluster, a tab, an object, or all that a field shows of these on
// the line.
struct CaretUnit {
    std::uint32_t begin = 0, end = 0; // in the display text
    Emu left = 0, right = 0;          // on the page
    bool isRight = false;             // runs from right to left
    std::size_t order = 0;            // its place from left to right
    const LineGlyphs* text = nullptr; // null for a tab and an object
};

// A place for the caret on a line.
struct CaretStop {
    std::uint32_t offset = 0; // in the display text
    Affinity affinity = Affinity::After;
    Emu x = 0;
};

// A line with its units, worked out for one question.
//
// Carets stand between the units: `units + 1` stops, the first at the left end. Where the direction changes,
// the two units beside a stop have different offsets there, and each of these is also at another stop. Every
// stop gets one of its two, so that a line has each offset once: see chooseSides().
class Geometry::LineView {
public:
    LineView(const LayoutState& state, const LineAt& at);

    // Whether the line goes on in the next one without a break, so that its end is also the start of that.
    static bool isWrapped(const Line& line, const InlineContent& content);
    static bool isLast(const Line& line, const InlineContent& content); // of the paragraph

    bool isRightToLeft() const { return isRight_; }
    std::size_t stops() const { return units_.size() + 1; }

    CaretStop stop(std::size_t index) const;

    // Whether left and right stop here: not in a field, and not at the end if that is the start of the next
    // line.
    bool isUsed(const CaretStop& stop) const {
        return isPlace(stop.offset) && !(stop.offset == line_.end && isWrapped(line_, content_));
    }

    // The place where something is shown: spaces at the end of the line do not reach out of the region.
    Emu shown(Emu x) const { return isRight_ ? std::max(x, edge_) : std::min(x, edge_); }

    // The stop where a caret is, with the text beside it, which is null if there is none.
    struct Found {
        std::size_t stop = 0;
        Emu x = 0;
        const LineGlyphs* text = nullptr;
    };
    Found find(const Caret& caret) const;

    Caret hit(Emu x) const; // the closest

    // The first or last place on the line that is not in a field.
    Caret end(bool isLast) const;

    // The caret of the document. An offset in a field goes to the side of the field that it is an end of.
    Caret caretAt(const CaretStop& stop) const;

    // The place where a caret of this paragraph is shown, which is before what is hidden there.
    Caret placeOf(const Caret& caret) const {
        const OffsetMap& map = content_.map;
        return {{caret.position.block, map.toModel(map.toDisplay(caret.position.offset))}, caret.affinity};
    }

    PageRect caretRect(const Found& found) const;

    // Adds what is selected of the text from `begin` to `end`. `isOver`: and the end of the paragraph.
    void select(std::uint32_t begin, std::uint32_t end, bool isOver, std::vector<PageRect>& rects) const;

private:
    bool isPlace(std::uint32_t offset) const {
        return content_.map.toDisplay(content_.map.toModel(offset)) == offset;
    }
    // Whether an empty line follows at the end of the text.
    bool isBrokenAtEnd() const;

    void addUnits();

    // Makes one unit of all that has no place for a caret in between, and puts the units from left to right.
    // Other text can stand between the parts of a field in two directions: the first part from the left is
    // the unit, and the others are only in areas_.
    void joinUnits();

    // A stop that takes the offset of one of its units takes it away from the other stop at which that offset
    // is. That one has to take the offset of its other unit, and so on. The stops at the ends of the line
    // have no choice, so they come first; every order of the bidirectional algorithm leaves each stop an
    // offset.
    void chooseSides();

    const PlacedFragment& placed_;
    const Fragment& fragment_;
    const Line& line_;
    const InlineContent& content_;
    std::size_t page_;
    Emu top_;
    bool isRight_;                 // the paragraph
    Emu edge_ = 0;                 // see shownEnd(); on the page
    std::vector<CaretUnit> units_; // from left to right
    struct Area {
        std::size_t unit = 0;
        Emu left = 0, right = 0;
        bool isUnit = true; // not another part of it
    };
    std::vector<Area> areas_;    // all of the line from left to right
    std::vector<bool> isOfLeft_; // for each stop, whether it has the offset of the unit to its left
};

} // namespace de
