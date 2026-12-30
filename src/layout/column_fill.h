#pragma once

#include "layout/body_text.h"
#include "layout/notes.h"
#include "layout/placed_floats.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

namespace de {

// Why a column ends.
enum class ColumnCause : std::uint8_t {
    Full,
    ColumnBreak,
    PageBreak,
    Section, // the next one begins, with what the break before it says
    Document
};

// Where a column begins, and what the one before it leaves behind.
struct ColumnStart {
    Spot at;
    bool isAfterBreak = false; // the space before the first paragraph is kept
    bool isInBox = false;      // the box of the paragraph before goes on in the one that begins here
    NotesLeft notes = {};      // that have their references before
    // The text has ended so in a column before, and only the notes go on beside it.
    std::optional<ColumnCause> ended = {};
};

// How a column ends, and where the text goes on.
struct ColumnEnd {
    using Cause = ColumnCause;
    Cause cause = Cause::Full;
    ColumnStart next;
};

// The size of a column, and what is above it.
struct ColumnRoom {
    Emu width = 0, height = 0; // of the text
    // Of text and notes together; header rows may take half of it. If the text may have less than this, the
    // notes have only the rest, however high the text is.
    Emu most = 0;
    // Nothing is above it on the page: it takes a line or a part of a row, even if that is too high. Else it
    // stays empty if its first lines, as far as they are kept together, do not fit.
    bool isOnTop = false;
    bool isFirst = false; // the first one on the page: a page break before a paragraph leaves no page empty
    Point corner = {};    // on the page
    bool isTrial = false; // all of its text was in columns of this page before, so its floats have places
};

// Fills one column with the text from a place on, a leaf or row at a time, up to the end of the column, of
// the section, or a break. The text must outlive it, and must not go on to the next page before putOn().
//
// Its notes stand at its foot (docs/SPEC.md 7.5). A line, or a part of a row, is only placed if all notes
// that it refers to begin there too; the first one on a page always is, but then its notes may all be left.
// Those that are left from before come first, with as much room as the first line does not need. If none of
// them fits beside it, or if it has notes too and there is no room for these, the column has only notes. So
// each column on top takes a line of text or of a note, and notes are only left of one line, or of one part
// of a row.
//
// Floats (SPEC 7.6). One that takes room gets its place on the page when a line with its place in the text
// would come into the column, before that line is there. If the line would leave the column anyway, as rules
// keep it with text that has no room, the float goes with it: this is tried first without the float. Lines go
// beside it, rows of tables below it, and the notes too. If nothing fits because of floats, the column stays
// empty, also on top of a page: the floats are not on the next one.
class ColumnFill {
public:
    ColumnFill(BodyText& text, PageFloats& floats, ColumnStart start, const ColumnRoom& room);

    // Places the next leaf, or what fits of it, or finds floats in it, which PageFloats::added() then says.
    // False when the column has ended.
    bool step();
    const ColumnEnd& end() const { return end_; } // once step() has returned false

    bool isEmpty() const { return pieces_.empty() && notes_.isEmpty(); }
    const NoteArea& notes() const { return notes_; }
    // Whether it has no text, and there are floats that can be why.
    bool isBlocked() const { return isEmpty() && isBesideFloats_; }
    // Whether this part of the page, which has been free of floats, has lines or notes of it.
    bool isCoveredBy(const Exclusion& part) const;
    // Whether a caret can stand in it.
    bool hasText() const;
    // Up to the end of the last line with the border below it.
    Emu height() const;
    // Up to where a section below begins, whose first leaf is this one: with the space after the last
    // paragraph.
    Emu heightWithSpace(std::size_t next) const;

    // Puts all of its text on the page, as the column with this index and corner.
    void putOn(PageLayout& page, Point corner, std::uint32_t column) const;

private:
    // The lines of one leaf, or rows of a table, from this place on.
    struct Piece {
        Spot first;
        Emu y = 0; // in the column
        std::size_t lines = 0;
        std::optional<PlacedRows> rows = {};
    };

    // Where the column could end, with the notes of the text before it.
    struct LastBreak {
        Spot at;
        NoteArea::Mark notes;
    };

    void begin(); // with the notes that are left
    // How high the text and the notes may be, beside what there is of the others.
    Emu textRoom() const { return std::min(room_.height, room_.most - notes_.height()); }
    Emu noteRoom(Emu textHeight) const {
        return std::min(room_.height < room_.most ? room_.most - room_.height : room_.most,
                        room_.most - std::max(textHeight, endOfFloats_));
    }
    // Looks again at the floats of the page.
    void seeFloats();
    // How high the first line of the next leaf comes, of which nothing is in the column yet.
    Emu topOf(const Flow& flow, bool isInBox) const;
    // Gives floats places that belong to the lines of the next leaf, which begin at `top`, as far as these
    // fit. If there are any, others may follow. `at`: the leaf beside the floats that there are.
    bool findFloats(const Spot& at, Emu top);
    // Whether this line of the next leaf would stay in the column if no more floats got places in it.
    bool wouldKeep(const Spot& line) const;
    LineRoom roomFrom(Emu top) const { return {exclusions_, top, room_.most}; }
    // Of what comes next: a line, or the least part of a row with the header that is repeated above it.
    Emu leastHeight();
    void placeRow(const LeafRow& next);
    // A row, or a part of it, below y_, with its notes. `mustPlace`: some of it, even if its notes are left.
    std::optional<PlacedRows> placeWithNotes(const TableAt& table, std::uint32_t row, std::uint32_t notes,
                                             bool mustPlace, bool isBelowRow);
    // Whether the rules for keeping together let the column end before this line, which comes next and is not
    // the first of it.
    bool mayBreakBefore(const Spot& place);
    // Ends it, since this place has no room, at the last place where it may end, or here if there is none.
    // All of its text goes on in the next one if it
    // is not on top.
    void finishFull(const Spot& place);
    // Leaves what is before `next`.
    void finish(const Spot& next, ColumnEnd::Cause cause);
    void finishBehindBreak(const Spot& next, bool isColumn);
    void leaveNotes(); // to the next column

    BodyText* text_;
    PageFloats* floats_;
    ColumnStart start_;
    ColumnRoom room_;
    std::size_t section_;
    std::vector<Piece> pieces_;
    std::optional<PlacedRows> header_; // repeated at the top, for the rows that come next
    Emu headerTop_ = 0;                // where that is
    NoteArea notes_;
    std::vector<Exclusion> exclusions_; // from the corner of the column, also those that are not in it
    Emu endOfFloats_ = 0;               // of those in it
    bool isBesideFloats_ = false;
    bool takesFloats_ = true;            // else those that have no place yet are left to the next one
    Spot at_;                            // what comes next
    Emu y_ = 0;                          // the end of the last line
    Emu below_ = 0;                      // how far the lines at the end of a table reach over that
    std::optional<LastBreak> lastBreak_; // the last place in it where the rules let it end
    bool hasBegun_ = false, hasEnded_ = false;
    ColumnEnd end_;
};

} // namespace de
