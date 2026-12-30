#pragma once

#include "layout/flow_cache.h"
#include "layout/layout_state.h"
#include "layout/notes.h"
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
    std::size_t leaf = 0, line = 0;     // of a row, how many lines of it are in earlier columns
    Ref<BreakState> inside = {};        // where a row goes on, or null
    std::uint32_t from = 0, before = 0; // `before` may wrap around, as fewer lines can be on earlier pages
    Emu width = 0;                      // of the lines
    Ref<Flow> around = {};              // the lines from there on beside floats, for this place only, or null

    std::size_t linesBefore() const { return before + static_cast<std::uint32_t>(line); }
};

// The text of the body of one version of a document, as lines and rows for the columns that it goes through.
// Remembers those of the page that is being filled, since they may go to another column or to the next page.
// Of a leaf that is new to it, it is first asked in the order of the text: it numbers the notes.
//
// A paragraph that goes on in a column of another width is broken again there, from its next line on. One
// with more than `mostRebroken` letters is not, to bound the time: it has the lines of the narrowest column
// everywhere.
//
// Beside floats, a paragraph has other lines too. Where it goes on without them, the next line often is one
// of those that it has where no float is: these are taken then, however long it is.
//
// The state and the cache must outlive it, and the document, derived data and leaves of the state must stay.
class BodyText {
public:
    static constexpr std::size_t mostRebroken = 5000;

    // `state` gets the columns of tables that it does not have yet.
    BodyText(LayoutState& state, FlowCache& cache)
        : state_(state), cache_(cache), tables_(state, cache), notesText_(state, cache) {}

    const Leaves& tree() const { return *state_.leaves; }
    const std::vector<Leaf>& leaves() const { return tree().all; }
    const LeafRow* rowOf(std::size_t leaf) const { return tree().rowOf(leaf); }
    // Behind the last leaf, that of the last one.
    std::size_t sectionOf(std::size_t leaf) const {
        const std::vector<Leaf>& all = leaves();
        return leaf < all.size() ? all[leaf].section : all.empty() ? 0 : all.back().section;
    }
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
    // The same place for a column of this width, where no float is.
    Spot forColumn(Spot place, Emu width);
    // The same place beside floats, that is, with the lines that begin in this room there. As it was if they
    // touch no float.
    Spot around(const Spot& place, const LineRoom& room);
    // Whether two leaves share one box in a column of this width, the second of which is the next one that
    // shows, or the end.
    bool isJoined(std::size_t above, std::size_t below, Emu width);

    // ---- Tables ----

    TableFlow& tables() { return tables_; }
    const TableAt& tableAt(std::size_t index); // one of Leaves::tables
    // The number of the note before this leaf, or one less than the first one of its section. May wrap
    // around.
    std::uint32_t notesBefore(std::size_t leaf) { return countedOf(leaf).notesBefore; }
    // Says the same for a table, for its repeated headers. Balancing can begin it again.
    void beginTable(std::size_t index, std::uint32_t notes) { notesBeforeTables_[index] = notes; }
    // The header rows of the table for a column that starts in it behind them, if they take no more than half
    // of this height.
    std::optional<PlacedRows> headerFor(const Spot& place, Emu height);

    // ---- Notes ----

    NoteText& notes() { return notesText_; }
    std::vector<NoteUse> notesOn(const Flow& flow, const Line& line) const {
        return flow.content && !flow.content->items.empty() ? de::notesOn(state_, *flow.content, line)
                                                            : std::vector<NoteUse>();
    }
    std::vector<NoteUse> notesOn(const PlacedRows& rows) const { return de::notesOn(state_, rows.content); }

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
    // Begins the numbers of notes anew if this section, or one before it that was not reached, says so.
    void enterSectionOf(std::size_t leaf);
    bool isRebroken(std::size_t leaf);

    LayoutState& state_;
    FlowCache& cache_;
    TableFlow tables_;
    std::map<std::size_t, Counted> counted_; // by leaf; hidden ones, which have no notes, are missing
    std::uint32_t notes_ = 0; // the number of the last note in all leaves up to the last in counted_
    std::optional<std::size_t> section_; // that notes_ counts in; none at the start of the document
    NoteText notesText_;
    std::size_t seen_ = 0;
    std::map<std::size_t, std::uint32_t> notesBeforeTables_; // by table, of those that were begun
    std::map<std::size_t, std::vector<ColumnSpan>> columns_; // by section
    std::optional<TableAt> table_;                           // the last one that was asked for
    std::size_t tableIndex_ = 0;
};

} // namespace de
