#pragma once

#include "layout/body_text.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace de {

// Where a column begins, and what the one before it leaves behind.
struct ColumnStart {
    Spot at;
    bool isAfterBreak = false; // the space before the first paragraph is kept
    bool isInBox = false;      // the box of the paragraph before goes on in the one that begins here
};

// How a column ends, and where the text goes on.
struct ColumnEnd {
    enum class Cause : std::uint8_t {
        Full,
        ColumnBreak,
        PageBreak,
        Section, // the next one begins, with what the break before it says
        Document
    };
    Cause cause = Cause::Full;
    ColumnStart next;
};

// The size of a column, and what is above it.
struct ColumnRoom {
    Emu width = 0, height = 0;
    Emu most = 0; // the height that it could have, of which header rows may take half
    // Nothing is above it on the page: it takes a line or a part of a row, even if that is too high. Else it
    // stays empty if its first lines, as far as they are kept together, do not fit.
    bool isOnTop = false;
    bool isFirst = false; // on top, and the first one: a page break before a paragraph leaves no page empty
};

// Fills one column with the text from a place on, a leaf or row at a time, up to the end of the column, of
// the section, or a break. The text must outlive it, and must not go on to the next page before putOn().
class ColumnFill {
public:
    ColumnFill(BodyText& text, ColumnStart start, const ColumnRoom& room);

    // Places the next leaf, or what fits of it. False when the column has ended.
    bool step();
    const ColumnEnd& end() const { return end_; } // once step() has returned false

    bool isEmpty() const { return pieces_.empty(); }
    // Whether a caret can stand in it.
    bool hasText() const;
    // Up to the end of the last line with the border below it.
    Emu height() const;
    // Up to where a section below begins, whose first leaf is this one: with the space after the last
    // paragraph.
    Emu heightWithSpace(std::size_t next) const;

    // Puts all of it on the page, as the column with this index and corner.
    void putOn(PageLayout& page, Point corner, std::uint32_t column) const;

private:
    // The lines of one leaf, or rows of a table, from this place on.
    struct Piece {
        Spot first;
        Emu y = 0; // in the column
        std::size_t lines = 0;
        std::optional<PlacedRows> rows = {};
    };

    void placeRow(const LeafRow& next);
    // Whether the rules for keeping together let the column end before this line, which comes next and is not
    // the first of it.
    bool mayBreakBefore(const Spot& place);
    // The last place where the column may end, or where it is full. All of it goes on in the next one if it
    // is not on top.
    Spot lastBreakOr(const Spot& place) const;
    // Leaves what is before `next`.
    void finish(const Spot& next, ColumnEnd::Cause cause);
    void finishBehindBreak(const Spot& next, bool isColumn);

    BodyText* text_;
    ColumnStart start_;
    ColumnRoom room_;
    std::size_t section_;
    std::vector<Piece> pieces_;
    std::optional<PlacedRows> header_; // repeated at the top, for the rows that come next
    Spot at_;                          // what comes next
    Emu y_ = 0;                        // the end of the last line
    Emu below_ = 0;                    // how far the lines at the end of a table reach over that
    std::optional<Spot> lastBreak_;    // the last place in it where the rules let it end
    bool hasEnded_ = false;
    ColumnEnd end_;
};

} // namespace de
