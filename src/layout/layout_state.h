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
    bool operator==(const BreakState&) const = default;
};

// Everything that what is on a page depends on, besides the blocks from there on (docs/SPEC.md 7.9): where
// the page starts in the text, and what the pages before it leave behind. It names no index and no page, so
// that it can be found again in another version of the document.
struct Checkpoint {
    BlockId block; // a paragraph or an opaque block; the first one of a row; none: the end of the document
    std::uint32_t offset = 0;           // where the first line begins, in the display text; 0 in a row
    std::uint32_t linesBefore = 0;      // lines of the paragraph, or of the row, on earlier pages
    std::uint32_t notesBefore = 0;      // numbered notes before this place, or before the row
    std::uint32_t notesBeforeTable = 0; // the same for the table that the page starts in, for its header
    Ref<BreakState> inside;             // the cells of a row that began on an earlier page, or null
    bool isInBox = false;               // the box of the paragraph before goes on in the one that begins here
    bool isAfterBreak = true;  // the start of the document, or behind a page or section break: space is kept
    Ref<SectionProps> section; // of the block; null at the end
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

// The part of a cell that is on the page. Cells merged into one are one, unless a page ends in them: then
// each has its own box, and only the first one has content.
struct CellBox {
    Rect rect; // from the middle of the borders beside it, and from the top of its upper one, to the next one
    BlockId table;
    std::uint32_t row = 0, rows = 1;       // in the table; `rows` of those merged into it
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

// What is on a page, or in a part of one. Everything has its place here, however deep the tables are nested:
// so painting, clicks and carets need no recursion.
struct Content {
    // From top to bottom, and in a row cell by cell; no hidden paragraphs. On a page, all lists have the body
    // first, column by column, then the header and then the footer.
    std::vector<PlacedFragment> items;
    std::vector<CellBox> cells;   // a cell comes before those of the tables in it
    std::vector<TableLine> lines; // on a page also those between columns
};
bool operator==(const Content&, const Content&); // deep

// Puts `added` there with its corner at this point, in the cell `around`.
void append(Content& to, const Content& added, Point at, std::uint32_t around = noCell);

// A column of the body on a page. Those of one section there are a band: they stand beside one another, and
// the band of the next section is below them.
struct BodyColumn {
    Rect rect; // as high as the text of the band, or up to the end of the body in the last band of a page
    std::uint32_t band = 0;
    bool operator==(const BodyColumn&) const = default;
};

// One page. Immutable once shared.
struct PageLayout : Content {
    Checkpoint start, end; // the end is the start of the next page
    Emu width = 0, height = 0;
    // The body has the margins of the first section on the page. Its columns are in `columns`.
    Region body, header{RegionKind::Header}, footer{RegionKind::Footer};
    std::vector<BodyColumn> columns; // in reading order; none if the body is one that no job has made

    // Left empty, so that the next section begins on an even or odd page.
    bool isBlank() const { return items.empty() && cells.empty() && end.block != BlockId{}; }
};
bool operator==(const PageLayout&, const PageLayout&); // deep

// A header or footer as it is on a page, or on several. Immutable.
struct RunningStory {
    Ref<Story> story;
    Emu width = 0;
    std::optional<std::pair<std::uint32_t, NumberFormat>> number; // of the page, if the story shows it
    Content content; // from the left edge of the body and the top of the first line
    Emu height = 0;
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

    bool isComplete() const { return !pages.empty() && pages.back()->end.block == BlockId{}; }
};
// Whether the pages are the same, deeply but for pages they share.
bool operator==(const LayoutState&, const LayoutState&);

} // namespace de
