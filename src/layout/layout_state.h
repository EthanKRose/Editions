#pragma once

#include "core/commands/sections.h"
#include "core/model/document.h"
#include "layout/derived_data.h"
#include "layout/fragment.h"
#include "layout/leaves.h"
#include "layout/region.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>
#include <vector>

namespace de {

// Where the content of a cell is cut at the end of a page, and goes on: at a line of a block, or in the cells
// of a row of a table in the cell. As the content of a split row, the breaks of its cells. Indexes are safe
// here: a place in a row is only compared with one in the same row.
struct BreakState {
    std::uint32_t block = 0; // paragraphs, opaque blocks and rows of tables count, as many as are finished
    std::uint32_t line = 0;
    std::vector<BreakState> cells; // not empty: the row has begun
    // Of a paragraph in a note: its lines count from this offset on, since it went on in another width.
    std::uint32_t from = 0;
    bool operator==(const BreakState&) const = default;
};

// A reference to a footnote, as a page shows it.
struct NoteUse {
    StoryId story;       // which the document has
    std::u16string mark; // its number, which also stands in front of its text; empty if it has none
    bool operator==(const NoteUse&) const = default;
};

// Notes whose references are placed, but of which nothing, or not all, is on a page yet (docs/SPEC.md 7.5).
// All are of one line or one part of a row, and share the list of those: there can be very many.
struct NotesLeft {
    Ref<std::vector<NoteUse>> all; // null: none are left
    std::size_t next = 0;          // of these; always one of them
    BreakState at = {};            // where that one goes on
    Emu width = 0;                 // of the column that `at` counts lines for; 0: nothing of it is placed

    bool isEmpty() const { return !all; }
    bool operator==(const NotesLeft&) const; // of what is left, deep
};

// A float by its place in the text.
struct FloatId {
    BlockId block;
    std::uint32_t offset = 0; // in the display text
    auto operator<=>(const FloatId&) const = default;
};

// Everything that what is on a page depends on, besides the blocks from there on (docs/SPEC.md 7.9): where
// the page starts in the text, and what the pages before it leave behind. It names no index and no page, so
// that it can be found again in another version of the document.
struct Checkpoint {
    BlockId block; // a paragraph or an opaque block; the first one of a row; none: the end of the document
    std::uint32_t offset = 0;           // where the first line begins, in the display text; 0 in a row
    std::uint32_t linesBefore = 0;      // lines of the paragraph, or of the row, on earlier pages
    std::uint32_t notesBefore = 0;      // the number of the note before this place, or before the row
    std::uint32_t notesBeforeTable = 0; // the same for the table that the page starts in, for its header
    Ref<BreakState> inside;             // the cells of a row that began on an earlier page, or null
    bool isInBox = false;               // the box of the paragraph before goes on in the one that begins here
    bool isAfterBreak = true; // the start of the document, or behind a page or section break: space is kept
    // Of the block; that of the last section if only notes are left; null at the end.
    Ref<SectionProps> section;
    NotesLeft notes = {}; // which have their references on pages before
    // With their places in the text from here on, but on a page before: they have pushed them here.
    std::vector<FloatId> floats = {};

    bool isEnd() const { return block == BlockId{} && notes.isEmpty(); }
};
bool operator==(const Checkpoint&, const Checkpoint&); // deep

inline constexpr std::uint32_t noCell = 0xFFFFFFFF;

// A fragment on the page.
struct PlacedFragment {
    Point origin; // its top left corner
    Ref<Fragment> fragment;
    Emu width = 0;               // of the region: the body, or a cell without its margins
    std::uint32_t cell = noCell; // the one it is in, an index in Content::cells
    bool isRepeated = false;     // of a header row that an earlier page has too: no place for a caret
    RegionKind region = RegionKind::Body; // of the page
    std::uint32_t inColumn = 0;           // in the body: an index in PageLayout::columns
};
bool operator==(const PlacedFragment&, const PlacedFragment&); // deep

// The part of a cell that is on the page. Cells merged into one are one box on each page.
struct CellBox {
    Rect rect; // from the middle of the borders beside it, and from the top of its upper one, to the next one
    BlockId table;
    std::uint32_t row = 0, rows = 1;       // the first one here, in the table; with those merged into it
    std::uint32_t column = 0, columns = 1; // of the grid
    std::uint32_t around = noCell;         // the cell that the table is in, an index in Content::cells
    Shading shading;
    bool isClipped = false; // the row has an exact height, so what does not fit in it is not shown
    bool isRepeated = false;
    RegionKind region = RegionKind::Body;
    std::uint32_t inColumn = 0; // as for a fragment
    bool operator==(const CellBox&) const = default;
};

// A border of cells: a straight line whose thickness is that of the border.
struct TableLine {
    Rect rect;
    bool isAcross = false; // from left to right, else from top to bottom
    Border border;
    Border corner; // of one across: the line that it meets at its right end; no style: none
    RegionKind region = RegionKind::Body;
    bool operator==(const TableLine&) const = default;
};

// A picture beside, behind or in front of the text (docs/SPEC.md 7.6).
struct PlacedFloat {
    Ref<Image> image; // never null; has a layout
    Rect rect;
    // What its place counts from, if that is the column and the paragraph: the left edge of the one, and
    // where the other began when the float was put there. A new place on the page counts from here too.
    Point from;
    FloatId id;
    std::optional<Position> at;  // of the same place in the text; none in what a field shows
    std::uint32_t cell = noCell; // the rest is as for a fragment
    bool isRepeated = false;
    RegionKind region = RegionKind::Body;
    std::uint32_t inColumn = 0;
};
bool operator==(const PlacedFloat&, const PlacedFloat&); // deep

// What is on a page, or in a part of one. Everything has its place here, however deep the tables are nested:
// so painting, clicks and carets need no recursion.
struct Content {
    // From top to bottom, and in a row cell by cell; no hidden paragraphs. On a page, all lists have the body
    // first, column by column, then the notes, the header and the footer.
    std::vector<PlacedFragment> items;
    std::vector<CellBox> cells;      // a cell comes before those of the tables in it
    std::vector<TableLine> lines;    // on a page also those between columns
    std::vector<PlacedFloat> floats; // in the order of the text; see stackOf()
};
bool operator==(const Content&, const Content&); // deep

// Puts `added` there with its corner at this point, in the cell `around`.
void append(Content& to, const Content& added, Point at, std::uint32_t around = noCell);

// A column of the body on a page. Those of one section there are a band: they stand beside one another, and
// the band of the next section is below them.
struct BodyColumn {
    // As high as the text of the band; in the last band of a page, up to its notes or the end of the body.
    Rect rect;
    std::uint32_t band = 0;
    bool operator==(const BodyColumn&) const = default;
};

// A footnote on a page, or what is there of it. Its fragments and cells stand together in the lists of the
// page, where RegionKind::Note says that they are of one.
struct PlacedNote {
    StoryId story;
    Rect rect;                  // of its text, as wide as the column
    std::uint32_t inColumn = 0; // an index in PageLayout::columns
    bool isBegun = false;       // on an earlier page or in an earlier column
    bool goesOn = false;
    std::uint32_t firstItem = 0, items = 0, firstCell = 0, cells = 0;
    bool operator==(const PlacedNote&) const = default;
};

// One page. Immutable once shared.
struct PageLayout : Content {
    Checkpoint start, end; // the end is the start of the next page
    Emu width = 0, height = 0;
    // The body has the margins of the first section on the page. Its columns are in `columns`.
    Region body, header{RegionKind::Header}, footer{RegionKind::Footer};
    std::vector<BodyColumn> columns; // in reading order; none if the body is one that no job has made
    std::vector<PlacedNote> notes;   // in reading order: section by section, and column by column

    // Left empty, so that the next section begins on an even or odd page.
    bool isBlank() const { return items.empty() && cells.empty() && floats.empty() && !end.isEnd(); }
};
bool operator==(const PageLayout&, const PageLayout&); // deep

// A header or footer as it is on a page, or on several. Immutable.
struct RunningStory {
    Ref<Story> story;
    Emu width = 0;
    std::optional<std::pair<std::uint32_t, NumberFormat>> number; // of the page, if the story shows it
    Content content; // from the left edge of the body and the top of the first line
    Emu height = 0;
    StoryPage on = {}; // the page that its floats are placed for
};

// The pages of one version of a document, from the first one on: all of them, or as far as a LayoutJob has
// got. Immutable; a copy shares the pages, and any thread may read it.
struct LayoutState {
    // How far a page goes, as indexes in `leaves`; one behind the last means the end of the document.
    struct Reach {
        std::size_t end = 0;  // the leaf at its end, in which the next page begins; the first of a row
        std::size_t seen = 0; // the last leaf that had a say in where it ends: not before `end`
        bool hasText = false; // whether a paragraph is on it that is not hidden (see page_builder.h)
        bool operator==(const Reach&) const = default;
    };

    // What a page is in its document. Apart from the page, which can stay the same when others come before
    // it.
    struct Role {
        // An index in Leaves::sections, and the number that core/commands has for it: the first section on
        // the page, which gives it its size, header and footer.
        std::size_t section = 0;
        std::size_t last = 0;                       // section on it
        std::uint32_t number = 1;                   // as sections count pages, not the place in `pages`
        PagePart part = PagePart::Default;          // which header and footer it has
        bool isBlank = false;                       // see PageLayout::isBlank()
        Ref<RunningStory> header = {}, footer = {}; // what these are made of; null: none
        bool operator==(const Role&) const;         // without what is on the page
    };

    Document document; // the version that was laid out
    DerivedData derived;
    Ref<Leaves> leaves = emptyOf<Leaves>(); // of the document
    std::vector<Ref<PageLayout>> pages;
    std::vector<Reach> reach; // of each page
    std::vector<Role> roles;  // the same
    // The columns of each table in Leaves::tables that is laid out or was in an earlier version: where they
    // begin, and the last one ends, from the left edge of the region and in the direction of the table.
    std::vector<Ref<std::vector<Emu>>> columns;

    bool isComplete() const { return !pages.empty() && pages.back()->end.isEnd(); }
    // Whether the pages that there are have the leaf up to its end, also if its cell goes on in later rows.
    bool hasAllOf(std::size_t leaf) const {
        return isComplete() || (!reach.empty() && reach.back().end > leaves->lastUnitOf(leaf));
    }
};
// Whether the pages are the same, deeply but for pages they share.
bool operator==(const LayoutState&, const LayoutState&);

} // namespace de
