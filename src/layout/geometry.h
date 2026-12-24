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

// Answers where text is on the pages of a layout, and what text is at a place there (docs/SPEC.md 10). Cheap
// to make; refers to the state, which must outlive it. Any thread may use it.
//
// A caret can stand at the grapheme boundaries of the paragraph's text, but not inside what a field shows,
// and once where text is hidden. A paragraph that is all hidden has no place: a caret in it is shown at the
// end of the paragraph before it, or else at the start of the next one, and moves on from there. Opaque
// blocks have no carets. Positions outside of the body, or on pages that are not laid out yet, are nowhere.
//
// In a table, the text goes on cell by cell, and Up and Down stay in the column. Headers that repeat, and
// what is in a cell that goes on from the one above it, have no place.
class Geometry {
public:
    explicit Geometry(const LayoutState& state) : state_(state) {}
    explicit Geometry(const LayoutState&&) = delete;

    // The caret closest to a place on a page, which may be outside of the text. A field counts as one: its
    // closer end is taken. On a page without text, the text before it. Empty only if there is no text at all.
    std::optional<Caret> hitTest(std::size_t page, Point point) const;

    // Without width, as high as the text beside it, or the line if that is empty.
    std::optional<PageRect> caretRect(const Caret& caret) const;

    // As high as the lines, from top to bottom. A selected end of a paragraph or line shows as a small
    // rectangle behind the text. None for a caret.
    // If the ends are in different cells of a table, whole cells: those of selectedCells() in core.
    // Only those on the pages from `first` up to but not including `last`.
    std::vector<PageRect> selectionRects(const Selection& selection, std::size_t first = 0,
                                         std::size_t last = std::numeric_limits<std::size_t>::max()) const;

    // Where a key takes the caret. `wantedX` is for Up and Down: the x on the page to stay close to, which
    // the caller keeps while these keys follow one another. The same caret if there is nowhere to go.
    //
    // Left and Right visit each caret of a line once, from one end to the other, also in mixed directions. At
    // its end they go on to the line that follows in the direction of the paragraph.
    Caret moveCaret(const Caret& caret, Move move, Emu wantedX = 0) const;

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
    Caret shown(const Caret& caret) const; // out of a paragraph that is hidden
    // The line with text that comes next in the document.
    std::optional<LineAt> textNeighbour(LineAt at, bool isNext) const;
    // The line below or above, in the same cell or else in the next one there.
    std::optional<LineAt> lineBeyond(LineAt at, bool isDown, Emu wantedX) const;
    std::optional<LineAt> endLineOf(std::size_t leaf, bool isLast) const; // of a paragraph
    std::optional<Caret> endOf(std::size_t leaf, bool isLast) const;
    Caret moveSideways(const Caret& caret, bool isRight) const;
    Caret moveByWord(const Caret& caret, bool isRight) const;
    Caret moveToLine(const Caret& caret, bool isDown, Emu wantedX) const;

    const LayoutState& state_;
};

} // namespace de
