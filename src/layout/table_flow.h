#pragma once

#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/row_store.h"

#include <cstddef>
#include <cstdint>
#include <limits>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace de {

// A table in a region. The document keeps it alive.
struct TableAt {
    const Table* table = nullptr;
    TableProps props;              // resolved
    Ref<std::vector<Emu>> columns; // see tableColumns()
    // A header that repeats: its last row, and the row right below it, which has the line between them.
    struct Header {
        std::uint32_t last = 0, below = 0;
    };
    std::optional<Header> header = {};
    // Rows from here on do not count as merged with those above: a header repeats without them.
    std::uint32_t end = std::numeric_limits<std::uint32_t>::max();
};

// Rows of a table, or a part of one, that are placed below one another.
struct PlacedRows {
    Content content;      // from the left edge of the region, and the top of the first of them
    Emu height = 0;       // up to where the next row begins
    Emu below = 0;        // how far the lines at the end reach below that
    std::size_t rows = 0; // that are finished
    std::uint32_t lines = 0;
    // Where the row behind these goes on: it has begun, or cells that are merged with it have. Then the page
    // is full.
    std::optional<BreakState> next;
};

// Lays out rows of tables for the version of the document in the state, and remembers them in the store of
// the cache by the row. A row that is known costs neither shaping nor breaking lines: only its lists, fields
// and neighbours are compared, by value. State and cache must outlive it, and the document, derived data and
// leaves of the state must stay as they are.
//
// Rules, where SPEC 7.7 leaves a choice:
// - Borders beside a cell lie on the edge of its columns and take no room; those above a row are in it, and
//   those below a table are below it. Margins that leave no room in a cell are none.
// - In a cell, a page can end behind any line: the rules for keeping lines together, and breaks of pages,
//   count only outside of tables. Nested tables do not repeat their headers. Word does the same.
// - The text of merged cells goes down over all their rows, also over the ends of pages; what is missing is
//   added to the last row. While the cell goes on in a next row, none gets higher for its text, except that
//   the first one has room for a line of it.
// - An exact height cuts off what is too high, unless the row is higher than a page.
//
// - Floats (SPEC 7.6) stay in the cell of their paragraph. One that takes room is not above the paragraph, is
//   on the same page as the line with its place in the text, and makes the cell higher if need be.
//
// Recurses with the nesting of tables, which importers and commands cap (DocumentLimits::blockNesting).
class TableFlow {
public:
    static constexpr Emu anyRoom = std::numeric_limits<Emu>::max() / 4;
    // Tables with more cells have the columns of their grid, to bound the time (SPEC 7.7).
    static constexpr std::size_t mostFittedCells = 5000;

    TableFlow(const LayoutState& state, FlowCache& cache) : state_(state), cache_(cache) {}

    // The columns of a table whose first leaf is this one, in a region of this width.
    Ref<std::vector<Emu>> columnsOf(const Table& table, std::size_t leaf, Emu width);
    // Of one of Leaves::tables, in the narrowest column of its section: it can go on in any of them.
    Ref<std::vector<Emu>> columnsOf(std::size_t table);
    TableAt at(const Table& table, Ref<std::vector<Emu>> columns);

    // What goes on a page or into a cell of a table from this row on, with this room below: the row, or as
    // many as are merged with it, or a part of it. Nothing if all of the row should go to the next page.
    // `leaf` is its first leaf, `notesBefore` counts the numbered notes before that.
    //
    // `from`: the `next` that an earlier page ended with in this row, or null. `mustPlace`: this is a new
    // page, so something of it is placed, even if it is too high. `isBelowRow`: the row above is right above
    // it, and has drawn the line between them.
    std::optional<PlacedRows> place(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                    std::uint32_t notesBefore, const BreakState* from, Emu room,
                                    bool mustPlace, bool isBelowRow);

    // What fits of a story from this place on, whose leaves are those of the state, below one another as in a
    // cell without margins. `mustPlace`: at least a line, even if that is too high.
    // `page`: for a header or footer. Its floats go where they say on the page, and do not make it higher.
    PlacedRows story(const BlockList& blocks, Emu width, const BreakState& from, Emu room, bool mustPlace,
                     const StoryPage* page = nullptr);
    // The leaf that the story goes on in, if that is a paragraph.
    std::optional<std::size_t> paragraphAt(const BlockList& blocks, const BreakState& at);

    // How many numbered notes are in the leaves from this one up to `end`.
    std::uint32_t notesIn(std::size_t leaf, std::size_t end);

    Ref<RowLook> lookOf(const Table& table, std::uint32_t row);
    // Whether the rows of a table belong together because cells of both are merged.
    bool isMergedUp(const Table& table, std::uint32_t row);
    // How many rows from the first one on repeat on each page. Counts no further than up to `last`, which
    // is one of them if the result is larger.
    std::uint32_t headersOf(const Table& table, std::uint32_t last);

private:
    struct CellFlow;
    struct CellLines;
    class CellFloats;
    struct Unit;
    class MergedRows;

    // How high the box of a cell is on the page, and over how many rows.
    struct Extent {
        Emu height = 0;
        std::uint32_t rows = 1;
    };

    RowPair pairOf(const Table& table, std::uint32_t below, Ref<RowLook> (&held)[2]);
    Ref<RowEntry> entryOf(const Table& table, std::uint32_t row);
    Ref<RowEntry> textOf(const Table& table, std::uint32_t row, std::size_t leaf);
    std::vector<Ref<RowNeeds>> needsOf(const Table& table, std::size_t leaf);
    Ref<RowNeeds> needsOf(const Table& table, std::uint32_t row, std::size_t leaf);
    ContentWidths needsOf(const BlockList& blocks, std::size_t& leaf);

    // All but the content of the cells. `isCut`: a page ends right above the row, so there are lines also
    // above cells that go on from the row before.
    RowLayout frameOf(const TableAt& table, std::uint32_t row, bool isCut = false);
    Ref<RowLayout> rowOf(const TableAt& table, std::uint32_t row, std::size_t leaf,
                         std::uint32_t notesBefore);
    // `known`: the whole row with the same text, for other columns or neighbours, or null.
    void fill(RowLayout& layout, const Row& row, std::size_t leaf, std::uint32_t notesBefore,
              const BreakState* from, Emu room, bool mustPlace, const RowLayout* known);
    // How far lines reach below this height, except for those that a row of an exact height cuts off.
    static Emu overflowOf(const Content& content, Emu height);
    // Puts into the cell what fits of its blocks, with this room for them and the margins.
    void flowInto(RowCell& cell, const BlockList& blocks, std::size_t leaf, std::uint32_t notesBefore,
                  const BreakState& from, Emu room, bool mustPlace);
    CellFlow flowCell(const BlockList& blocks, std::size_t leaf, std::uint32_t notesBefore, Emu width,
                      const BreakState& from, Emu room, bool mustPlace, CellFloats& floats);
    // Gives the floats of the paragraph their places, and the lines new ones beside these.
    void findFloats(CellLines& lines, CellFloats& floats, Emu room);
    Ref<std::vector<Unit>> unitsOf(const BlockList& blocks, std::size_t leaf);

    // The same as place() for a row that is merged with others, and these.
    std::optional<PlacedRows> placeMerged(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                          std::uint32_t notesBefore, const BreakState* from, Emu room,
                                          bool mustPlace, bool isBelowRow);
    // Puts a row of this height below `to`. `extents`: of each cell with those merged into it, or null.
    static void add(PlacedRows& to, const TableAt& table, std::uint32_t row, const RowLayout& layout,
                    Emu height, const std::vector<Extent>* extents, bool isBelowRow);
    static void addCell(PlacedRows& to, const TableAt& table, std::uint32_t row, const RowCell& cell,
                        Emu roomAbove, const Extent& extent, bool isClipped);

    // Of rows of a table from `first` on: the row and the index of the cell in which each cell starts, and
    // how many leaves come before the row, with one more entry for the end.
    struct MergeStarts {
        std::uint32_t first = 0;
        std::vector<std::vector<std::pair<std::uint32_t, std::uint32_t>>> cells;
        std::vector<std::size_t> leaves;
    };
    // Has the row. Kept, as a merged cell over many pages would else be followed up on each of them.
    const MergeStarts& startsOf(const Table& table, std::uint32_t row);

    const LayoutState& state_;
    FlowCache& cache_;
    std::map<const Table*, MergeStarts> starts_;

    // Of the last long cell: each of its pages would else look at all of its blocks. It is in the document of
    // the state, which holds it.
    struct LongCell {
        const BlockList* blocks = nullptr;
        std::size_t leaf = 0;
        Ref<std::vector<Unit>> units;
    };
    LongCell longCell_;

    // The lines below the row that was made last, which are those above the next one. The looks are of one
    // version of a row in one table.
    struct Between {
        Ref<RowLook> above, below;
        Ref<std::vector<Emu>> columns;
        std::vector<TableLine> lines;
    };
    Between last_;
};

} // namespace de
