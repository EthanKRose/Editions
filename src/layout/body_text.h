#pragma once

#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/section_columns.h"
#include "layout/table_flow.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <vector>

namespace de {

// A line of a leaf, or a row by its first leaf, or the end of the document. The lines of a paragraph are
// those for the column that the place was reached in: from this offset on, behind so many others.
struct Spot {
    std::size_t leaf = 0, line = 0; // of a row, how many lines of it are in earlier columns
    Ref<BreakState> inside = {};    // where a row goes on, or null
    std::uint32_t from = 0, before = 0;
    Emu width = 0; // of the lines

    std::size_t linesBefore() const { return before + line; }
};

// The text of the body of one version of a document, as lines and rows for the columns that it goes through.
// Remembers those of the page that is being filled, since they may go to another column or to the next page.
// Of a leaf that is new to it, it is first asked in the order of the text: it counts the notes.
//
// A paragraph that goes on in a column of another width is broken again there, from its next line on. One
// with more than `mostRebroken` letters is not, to bound the time: it has the lines of the narrowest column
// everywhere.
//
// The state and the cache must outlive it, and the document, derived data and leaves of the state must stay.
class BodyText {
public:
    static constexpr std::size_t mostRebroken = 5000;

    // `state` gets the columns of tables that it does not have yet.
    BodyText(LayoutState& state, FlowCache& cache) : state_(state), cache_(cache), tables_(state, cache) {}

    const Leaves& tree() const { return *state_.leaves; }
    const std::vector<Leaf>& leaves() const { return tree().all; }
    const LeafRow* rowOf(std::size_t leaf) const { return tree().rowOf(leaf); }
    std::size_t sectionOf(std::size_t leaf) const { return leaves()[leaf].section; }
    const std::vector<ColumnSpan>& columnsOf(std::size_t section);

    // Whether pages leave out this leaf. One in a table never is: its row has a line.
    bool isHidden(std::size_t leaf);
    // The first leaf from this one on that is not hidden, or the end of the document. If no paragraph shows
    // before it, there is none that a caret could stand in, so the last one shows although it is hidden: an
    // empty line. It is the last leaf (SPEC 4.3, rule 1).
    std::size_t shownFrom(std::size_t leaf);
    bool hasText = false; // a paragraph is not hidden so far

    // The last leaf that had a say in where the page ends.
    void see(std::size_t leaf) { seen_ = std::max(seen_, leaf); }
    std::size_t seen() const { return seen_; }

    // ---- Lines ----

    // Resolved; empty for a row and an opaque block.
    Ref<ParagraphProps> propsOf(std::size_t leaf);
    // Those of the paragraph or opaque block at the place.
    const Flow& flowOf(const Spot& place);
    // The same place for a column of this width.
    Spot forColumn(Spot place, Emu width);
    // Whether two leaves share one box in a column of this width, the second of which is the next one that
    // shows, or the end.
    bool isJoined(std::size_t above, std::size_t below, Emu width);

    // ---- Tables ----

    TableFlow& tables() { return tables_; }
    const TableAt& tableAt(std::size_t index); // one of Leaves::tables
    std::uint32_t notesBefore(std::size_t leaf) { return countedOf(leaf).notesBefore; }
    // Says how many notes are before a table, for its repeated headers. Balancing can begin it again.
    void beginTable(std::size_t index, std::uint32_t notes) { notesBeforeTables_[index] = notes; }
    // The header rows of the table for a column that starts in it behind them, if they take no more than half
    // of this height.
    std::optional<PlacedRows> headerFor(const Spot& place, Emu height);

    // ---- Pages ----

    // Where a page starts that begins with this place. Forgets the leaves before it.
    Checkpoint endPage(const Spot& place, bool isAfterBreak);
    // The place where a page starts, whose first leaf is this one. If all else is forgotten, `isNew`.
    Spot startPage(const Checkpoint& start, std::size_t leaf, bool isNew);

private:
    struct Lines {
        std::uint32_t from = 0;
        Emu width = 0;
        Flow flow;
    };
    struct Counted {
        std::uint32_t notesBefore = 0;
        std::deque<Lines>
            lines; // for each width and start that was asked for; a reference to one stays right
        // How many notes are before an offset. It goes on from there: a paragraph over many pages is counted
        // once, not once for each of them.
        Ref<InlineContent> content = nullptr;
        std::size_t next = 0;
        std::uint32_t notes = 0;
        std::uint32_t countTo(std::uint32_t offset);
    };
    Counted& countedOf(std::size_t leaf);
    bool isRebroken(std::size_t leaf);

    LayoutState& state_;
    FlowCache& cache_;
    TableFlow tables_;
    std::map<std::size_t, Counted> counted_; // by leaf; hidden ones, which have no notes, are missing
    std::uint32_t notes_ = 0;                // numbered ones in all leaves up to the last in counted_
    std::size_t seen_ = 0;
    std::map<std::size_t, std::uint32_t> notesBeforeTables_; // by table, of those that were begun
    std::map<std::size_t, std::vector<ColumnSpan>> columns_; // by section
    std::optional<TableAt> table_;                           // the last one that was asked for
    std::size_t tableIndex_ = 0;
};

} // namespace de
