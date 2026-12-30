#pragma once

#include "core/commands/tables.h"
#include "core/edit/editor.h"
#include "layout/layout_state.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <vector>

namespace de {

// Which character a caret stands beside. It matters where the two around it are not next to each other: at
// the end of a line that goes on in the next one, and where the direction changes.
enum class Affinity : std::uint8_t { Before, After };

struct Caret {
    Position position;
    Affinity affinity = Affinity::After;
    bool operator==(const Caret&) const = default;
};

enum class Move : std::uint8_t {
    Left, // to the next caret on the screen
    Right,
    WordLeft, // by the words of core, backwards in a left-to-right paragraph and forwards in another
    WordRight,
    Up,
    Down,
    LineStart, // of the line as it is shown
    LineEnd,
    DocumentStart, // of the body
    DocumentEnd
};

// A rectangle on a page, by the index of the page.
struct PageRect {
    std::size_t page = 0;
    Rect rect;
    bool operator==(const PageRect&) const = default;
};

// The part of a page that a click is in, and which header, footer or note that is.
struct PageArea {
    RegionKind kind = RegionKind::Body;
    std::size_t section = 0; // as headerFooterOf() counts them
    PagePart part = PagePart::Default;
    std::optional<StoryId> story = {}; // that a header or footer shows, if there is one; that of a note
    bool operator==(const PageArea&) const = default;
};

// Answers where text is on the pages of a layout, and what text is at a place there (docs/SPEC.md 10). Cheap
// to make; refers to the state, which must outlive it. Any thread may use it.
//
// A caret can stand at the grapheme boundaries of the paragraph's text, but not inside what a field shows,
// and once where text is hidden. A paragraph that is all hidden has no place: a caret in it is shown at the
// end of the paragraph before it, or else at the start of the next one, and moves on from there. Opaque
// blocks have no carets. Positions on pages that are not laid out yet are nowhere.
//
// A header or footer is on many pages at once. So the questions take the page that the user is at; the answer
// is for the one closest to that which shows the story, and says which one it is. The keys stay in the story.
// What is cut off from it has no place, and no key or click goes there; a line of which the top shows is not
// cut off. For the body, that page does not matter.
//
// A note can go over several columns and pages. The keys stay in it too; acrossNote() is the way between it
// and its reference. If there are two references to one note, it is there twice, and the page decides.
//
// In a table, the text goes on cell by cell, and Up and Down stay in the column. Headers that repeat, and
// what is in a cell that goes on from the one above it, have no place.
//
// Up and Down follow the text: from the foot of a column to the head of the next one, and into the section
// below. They keep as far from the left edge of a column as they were in the one that they come from.
class Geometry {
public:
    explicit Geometry(const LayoutState& state) : state_(state) {}
    explicit Geometry(const LayoutState&&) = delete;

    // The caret closest to a place on a page, which may be outside of the text. A field counts as one: its
    // closer end is taken. In a column or on a page without text, the text before it. Empty only if there is
    // no text at all. In the header or footer if that is the region, or in the closest note of the page;
    // empty if the page has none. `note`: in this one, where it is closest to the page, or empty.
    std::optional<Caret> hitTest(std::size_t page, Point point, RegionKind region = RegionKind::Body,
                                 StoryId note = {}) const;
    // Above the body is the header, and below it the footer, also of a page that has none. Beside a note is
    // the note, unless text is closer. Empty if there is no such page.
    std::optional<PageArea> areaAt(std::size_t page, Point point) const;

    // Without width, as high as the text beside it, or the line if that is empty.
    std::optional<PageRect> caretRect(const Caret& caret, std::size_t page = 0) const;

    // As high as the lines, from top to bottom. A selected end of a paragraph or line shows as a small
    // rectangle behind the text. None for a caret.
    // If the ends are in different cells of a table, whole cells: those of selectedCells() in core.
    // Only those on the pages from `first` up to but not including `last`.
    std::vector<PageRect> selectionRects(const Selection& selection, std::size_t first = 0,
                                         std::size_t last = std::numeric_limits<std::size_t>::max(),
                                         std::size_t page = 0) const;

    // Where a key takes the caret. `wantedX` is for Up and Down: the x on the page to stay close to, which
    // the caller keeps while these keys follow one another. The same caret if there is nowhere to go.
    //
    // Left and Right visit each caret of a line once, from one end to the other, also in mixed directions. At
    // its end they go on to the line that follows in the direction of the paragraph.
    Caret moveCaret(const Caret& caret, Move move, Emu wantedX = 0, std::size_t page = 0) const;

    // From a place beside the reference to a footnote to the start of its text, and from a place in a
    // footnote to its reference, behind that. Empty elsewhere.
    std::optional<Caret> acrossNote(const Position& position) const;

    // All the text of the cell after or before this place in the innermost table there, in reading order. Of
    // merged cells only the first counts. Empty outside of a table, and at its last or first cell.
    std::optional<Selection> cellBeside(const Position& position, bool isNext) const;

private:
    // A line, by its indexes in the state.
    struct LineAt {
        std::size_t page = 0, item = 0, line = 0;
        auto operator<=>(const LineAt&) const = default;
    };
    class LineView;
    class Regions;
    // A header, a footer or a note as a document, whose body it is. All questions are answered there.
    struct Alone {
        LayoutState state;
        std::vector<std::size_t> pages; // that those of the state are on: one of a header
        Emu end = 0;                    // of what shows of it
    };
    // `isWhole`: with the lines that are cut off. None if the page has none.
    std::optional<Alone> aloneAt(std::size_t page, RegionKind kind, bool isWhole) const;
    static const PlacedNote* closestNote(const PageLayout& page, Point point); // null if there is none
    // The same, but null if a column of the body is closer. That ends above its notes.
    static const PlacedNote* noteAt(const PageLayout& page, Point point);
    std::optional<Alone> noteAlone(StoryId note, std::size_t page) const; // where it is closest to the page
    std::optional<Alone> aloneWith(BlockId block, std::size_t page, bool isWhole) const; // none for the body

    std::optional<std::size_t> leafOf(BlockId block) const;
    std::optional<LineAt> lineOf(const Caret& caret) const;
    std::optional<LineAt> lineOf(std::size_t leaf, const Caret& caret) const; // which is in this leaf
    // The first page that can have something of the leaf.
    std::size_t firstPageOf(std::size_t leaf) const;
    std::vector<PageRect> cellRects(const SelectedCells& selected, std::size_t outermost, std::size_t first,
                                    std::size_t last) const;
    // Whether pages leave out this leaf, a paragraph.
    bool isHidden(std::size_t leaf) const;
    // The closest leaf from this one on that is a paragraph with a line, or not laid out yet; or none.
    std::optional<std::size_t> shownFrom(std::size_t leaf, bool isNext) const;
    // Out of a paragraph that is hidden, or of the end of one that is cut off in this state.
    Caret shown(const Caret& caret) const;
    bool isShown(const Caret& caret) const { return shown(caret) == caret; }
    // The line with text that comes next in the document.
    std::optional<LineAt> textNeighbour(LineAt at, bool isNext) const;
    // The line below or above, in the same cell or else in the next one there.
    std::optional<LineAt> lineBeyond(LineAt at, bool isDown, Emu wantedX) const;
    // Where Up and Down go in a column of this page, if they come from this x, perhaps in another column.
    Emu xInColumn(std::size_t page, std::size_t column, Emu wantedX) const;
    std::optional<LineAt> endLineOf(std::size_t leaf, bool isLast) const; // of a paragraph
    std::optional<Caret> endOf(std::size_t leaf, bool isLast) const;
    Caret moveSideways(const Caret& caret, bool isRight) const;
    Caret moveByWord(const Caret& caret, bool isRight) const;
    Caret moveToLine(const Caret& caret, bool isDown, Emu wantedX) const;

    const LayoutState& state_;
};

} // namespace de
