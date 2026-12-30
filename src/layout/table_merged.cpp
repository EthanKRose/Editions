// The part of TableFlow that puts rows on a page whose cells are merged with those of others.

#include "layout/table_flow.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <ranges>
#include <utility>
#include <vector>

namespace de {

// One call of placeMerged(): it places rows from the top down until all that are merged with one another are
// there, or the page is full.
//
// A cell that goes on below a row does not keep it from being finished, only its last row waits for its text.
// So each page that must have something finishes a row or places a line of the first one, and no text,
// however high, needs more pages than it has lines and rows.
class TableFlow::MergedRows {
public:
    MergedRows(TableFlow& flow, const TableAt& table, std::uint32_t row, std::size_t leaf,
               std::uint32_t notesBefore, const BreakState* from, Emu room, bool mustPlace)
        : flow_(flow), table_(table), node_(*table.table), first_(row), leaf_(leaf), notes_(notesBefore),
          from_(from), room_(room), mustPlace_(mustPlace) {}

    std::optional<PlacedRows> place(bool isBelowRow) {
        while (placeNext()) {
        }
        if (rows_.empty())
            return {};
        const std::uint32_t behind = first_ + static_cast<std::uint32_t>(rows_.size());
        if (!next_ && goesOnIn(behind))
            endBefore(behind);
        return result(isBelowRow);
    }

private:
    // A merged cell as far as it is on this page.
    struct Merge {
        RowCell cell; // the look of its first cell, with the text that is on this page
        const BlockList* blocks = nullptr;
        std::size_t leaf = 0; // the first one of the blocks
        std::uint32_t notesBefore = 0;
        BreakState from;
        bool isCarried = false;         // it began on an earlier page
        std::size_t row = 0, index = 0; // else where it is in rows_
        Emu top = 0, roomAbove = 0;     // of its box, and of the lines in that
        Extent extent = {0, 0};         // so far
        bool isLast = false;            // which is its last one

        // How high the box is for the text in it, and for all of the text: more than any page if that is
        // unknown.
        Emu height() const { return roomAbove + cell.marginTop + cell.contentHeight + cell.marginBottom; }
        Emu needed() const { return cell.isDone ? height() : anyRoom; }
    };
    struct OnPage {
        RowLayout layout;
        Emu height = 0;
        std::vector<Extent> extents; // of the cells
        // The lines below it if the page ends there: also below cells that go on. None if no cell does.
        std::vector<TableLine> cut;
    };

    // Whether cells of the row are merged with those above.
    bool goesOnIn(std::uint32_t row) const { return row < table_.end && flow_.isMergedUp(node_, row); }

    // The one that has a cell of the next row in it, at this place.
    Merge* openAt(const Place& place) {
        const auto found = open_.find(place);
        return found == open_.end() ? nullptr : &merges_[found->second];
    }

    // Makes the text of a merged cell end at this height of the page, if it needs more.
    void endAt(Merge& merge, Emu end, bool mustPlace) const {
        merge.cell.alignment = VerticalAlignment::Top;
        if (!merge.cell.isDone || merge.height() > end - merge.top) // also in endless room
            flow_.flowInto(merge.cell, *merge.blocks, merge.leaf, merge.notesBefore, merge.from,
                           end - merge.top - merge.roomAbove, mustPlace);
    }

    // The merged cells that began on an earlier page, with their text up to `end`.
    void findCarried(const RowLayout& layout, Emu end, bool mustPlace) {
        if (!flow_.isMergedUp(node_, first_))
            return;
        const MergeStarts& starts = flow_.startsOf(node_, first_);
        const std::size_t atRow = first_ - starts.first;
        std::map<std::uint32_t, RowLayout> frames; // of the rows in which they start
        for (std::size_t i = 0; i < layout.cells.size(); ++i) {
            if (!layout.cells[i].isMergedUp)
                continue;
            const auto [row, cell] = starts.cells[atRow][i];
            const std::vector<Ref<Cell>>& cells = node_.rows[row]->cells;
            const auto frame = frames.find(row);
            Merge merge;
            merge.cell =
                (frame != frames.end() ? frame : frames.emplace(row, flow_.frameOf(table_, row)).first)
                    ->second.cells[cell];
            merge.cell.isDone = false;
            merge.blocks = &cells[cell]->children;
            merge.leaf = leaf_ - (starts.leaves[atRow] - starts.leaves[row - starts.first]);
            for (std::size_t before = 0; before < cell; ++before)
                merge.leaf += leavesIn(cells[before]->children);
            merge.from = from_ ? from_->cells[i] : BreakState();
            merge.isCarried = true;
            merge.roomAbove = layout.roomAbove;
            merges_.push_back(std::move(merge));
        }
        std::ranges::sort(merges_, {}, &Merge::leaf); // the text on a page is in its order
        for (std::size_t i = 0; i < merges_.size(); ++i)
            open_.emplace(merges_[i].cell.place, i);
        std::size_t leaf = leaf_;
        std::uint32_t notes = notes_;
        for (Merge& merge : merges_ | std::views::reverse) {
            notes -= flow_.notesIn(merge.leaf, leaf);
            leaf = merge.leaf;
            merge.notesBefore = notes;
            endAt(merge, end, mustPlace);
        }
    }

    // How high the row is for its text, and for that of the merged cells that end in it.
    Emu heightOf(const RowLayout& layout, Emu least) const {
        Emu result = std::max(least, layout.isExact ? 0 : layout.roomAbove);
        for (const RowCell& cell : layout.cells) {
            Emu needed = layout.roomAbove + cell.marginTop + cell.contentHeight + cell.marginBottom;
            if (cell.isMergedDown && !cell.isMergedUp) // room for one line; the others may go on below
                needed = cell.content->items.empty()
                             ? 0
                             : needed - cell.contentHeight +
                                   cell.content->items.front().fragment->lines.front().y +
                                   cell.content->items.front().fragment->lines.front().line->height;
            if (!layout.isExact)
                result = std::max(result, needed);
        }
        for (const auto& [place, index] : open_)
            if (const Merge& merge = merges_[index]; merge.isLast)
                result = std::max(result, merge.needed() - (y_ - merge.top));
        return result;
    }

    // Whether an earlier page has a part of this row, the first one here, and not only of the cells from
    // above.
    bool hasBegun(std::uint32_t row) const {
        Ref<RowLook> held[2];
        const RowPair rows = flow_.pairOf(node_, row, held);
        for (std::size_t i = 0; from_ && i < from_->cells.size(); ++i)
            if (from_->cells[i] != BreakState() && !de::isMergedUp(rows, i))
                return true;
        return false;
    }

    // Whether all is there of the cells that are not merged with others below. Those above are merges_.
    static bool isDone(const RowLayout& layout) {
        return std::ranges::all_of(layout.cells, [](const RowCell& cell) {
            return cell.isDone || cell.isMergedUp || cell.isMergedDown;
        });
    }

    // Puts the next row on the page, or a part of it. Whether another one can follow.
    bool placeNext() {
        const auto row = first_ + static_cast<std::uint32_t>(rows_.size());
        const bool isFirst = rows_.empty(), isForced = mustPlace_ && isFirst;
        const bool isRest = isFirst && hasBegun(row);
        const bool goesOn = goesOnIn(row + 1);
        OnPage now;
        if (isRest) {
            now.layout = flow_.frameOf(table_, row, true);
            now.layout.isExact = false; // what is left takes the room that it needs
        } else {
            now.layout = *flow_.rowOf(table_, row, leaf_, notes_);
            if (isFirst && from_) { // the page before ended above it
                RowLayout frame = flow_.frameOf(table_, row, true);
                now.layout.top = std::move(frame.top);
                now.layout.roomAbove = frame.roomAbove;
            }
        }
        RowLayout& layout = now.layout;
        if (row + 1 == table_.end)
            for (RowCell& cell : layout.cells)
                cell.isMergedDown = false;
        Emu below = layout.roomBelow;
        if (goesOn) {
            Ref<RowLook> held[2];
            RowPair rows = flow_.pairOf(node_, row + 1, held);
            rows.isApart = true;
            now.cut = linesAcross(table_.props, rows, *table_.columns);
            for (const TableLine& line : now.cut)
                below = std::max(below, line.rect.height);
        }
        const Emu end = room_ - below;
        if (isRest)
            flow_.fill(layout, *node_.rows[row], leaf_, notes_, from_, end, isForced, nullptr);
        if (isFirst)
            findCarried(layout, end, isForced);
        for (const RowCell& cell : layout.cells)
            if (Merge* merge = cell.isMergedUp ? openAt(cell.place) : nullptr)
                merge->isLast = !cell.isMergedDown;
        const Emu least = isRest ? 0 : layout.least;
        if (const Emu height = heightOf(layout, least); isDone(layout) && y_ + height <= end) {
            add(std::move(now), height);
            return goesOn;
        }

        if (!isForced && !isRest && (layout.isWhole || layout.isExact))
            return false;
        if (!isRest) {
            layout = flow_.frameOf(table_, row, isFirst && from_);
            flow_.fill(layout, *node_.rows[row], leaf_, notes_, nullptr, end - y_, isForced, nullptr);
        }
        layout.isExact = false;
        for (RowCell& cell : layout.cells)
            cell.alignment = VerticalAlignment::Top;
        bool isAll = isDone(layout), hasNew = layout.lines > 0;
        for (const auto& [place, index] : open_) {
            Merge& merge = merges_[index];
            if (!merge.isLast)
                continue;
            Merge without = merge; // if the page ended above this row
            endAt(without, y_, false);
            endAt(merge, end, isForced);
            isAll = isAll && merge.cell.isDone;
            hasNew =
                hasNew || (merge.cell.lines > 0 && (y_ == merge.top || without.cell.next != merge.cell.next));
        }
        // If all of the text fits, only height is missing: the row goes to the next page as a whole.
        if (!isForced && (isAll ? !isRest : !hasNew))
            return false;

        Emu height = isAll ? heightOf(layout, least) : layout.height;
        if (!isAll) { // the page ends here, so there is room for all that goes on below
            BreakState next;
            for (const auto& [place, index] : open_) {
                Merge& merge = merges_[index];
                if (!merge.isLast)
                    endAt(merge, end, isForced);
                height = std::max(height, merge.height() - (y_ - merge.top));
            }
            for (const RowCell& cell : layout.cells) {
                const Merge* merge = cell.isMergedUp ? openAt(cell.place) : nullptr;
                next.cells.push_back(merge ? merge->cell.next : cell.next);
            }
            next_ = std::move(next);
        }
        height = std::max(std::min(height, end - y_), layout.roomAbove);
        if (isForced) { // it has lines, although the cell around it may leave it no room
            isFirstForced_ = true;
            const auto reach = [&](const RowCell& cell) {
                if (cell.lines > 0)
                    height =
                        std::max(height, layout.roomAbove + cell.marginTop + overflowOf(*cell.content, 0));
            };
            std::ranges::for_each(layout.cells, reach);
            for (const Merge& merge : merges_)
                if (merge.isLast || next_)
                    reach(merge.cell);
        }
        add(std::move(now), height);
        return isAll && goesOn;
    }

    void add(OnPage now, Emu height) {
        const Row& row = *node_.rows[first_ + rows_.size()];
        const RowLayout& layout = now.layout;
        for (std::size_t i = 0; i < layout.cells.size(); ++i) {
            const RowCell& cell = layout.cells[i];
            const std::size_t behind = leaf_ + leavesIn(row.cells[i]->children);
            if (Merge* above = cell.isMergedUp ? openAt(cell.place) : nullptr) {
                above->extent.height += height;
                ++above->extent.rows;
                if (!cell.isMergedDown)
                    open_.erase(cell.place);
            } else if (cell.isMergedDown) {
                Merge merge;
                merge.cell = cell;
                merge.blocks = &row.cells[i]->children;
                merge.leaf = leaf_;
                merge.notesBefore = notes_;
                merge.from = from_ && rows_.empty() ? from_->cells[i] : BreakState();
                merge.row = rows_.size();
                merge.index = i;
                merge.top = y_;
                merge.roomAbove = layout.roomAbove;
                merge.extent = {height, 1};
                open_[cell.place] = merges_.size();
                merges_.push_back(std::move(merge));
            }
            notes_ += flow_.notesIn(leaf_, behind);
            leaf_ = behind;
        }
        now.extents.assign(layout.cells.size(), {height, 1});
        now.height = height;
        rows_.push_back(std::move(now));
        y_ += height;
    }

    // The page ends before this row, in the merged cells that go on in it.
    void endBefore(std::uint32_t row) {
        for (const auto& [place, index] : open_) {
            Merge& merge = merges_[index];
            endAt(merge, std::min(y_, room_), isFirstForced_ && !merge.isCarried && merge.row == 0);
        }
        BreakState next;
        Ref<RowLook> held[2];
        const RowPair rows = flow_.pairOf(node_, row, held);
        for (std::size_t i = 0; i < rows.below->cells.size(); ++i) {
            const Merge* merge = de::isMergedUp(rows, i) ? openAt(rows.belowLook->places[i]) : nullptr;
            next.cells.push_back(merge ? merge->cell.next : BreakState());
        }
        next_ = std::move(next);
        isCut_ = true;
    }

    PlacedRows result(bool isBelowRow) {
        PlacedRows result;
        for (Merge& merge : merges_) {
            if (merge.isCarried) {
                result.lines += merge.cell.lines;
                addCell(result, table_, first_, merge.cell, merge.roomAbove, merge.extent, false);
            } else {
                rows_[merge.row].extents[merge.index] = merge.extent;
                rows_[merge.row].layout.cells[merge.index] = std::move(merge.cell);
            }
        }
        const bool isPart = next_ && !isCut_; // of the last row
        if (OnPage& last = rows_.back(); next_ && !last.cut.empty()) {
            last.layout.bottom = std::move(last.cut);
            for (const TableLine& line : last.layout.bottom)
                last.layout.roomBelow = std::max(last.layout.roomBelow, line.rect.height);
        }
        for (std::size_t i = 0; i < rows_.size(); ++i)
            TableFlow::add(result, table_, first_ + static_cast<std::uint32_t>(i), rows_[i].layout,
                           rows_[i].height, &rows_[i].extents, i > 0 || isBelowRow);
        result.rows = rows_.size() - (isPart ? 1U : 0U);
        result.next = std::move(next_);
        return result;
    }

    TableFlow& flow_;
    const TableAt& table_;
    const Table& node_;
    const std::uint32_t first_;
    std::size_t leaf_; // the first one of the next row
    std::uint32_t notes_;
    const BreakState* from_;
    const Emu room_;
    const bool mustPlace_;

    std::vector<OnPage> rows_;
    std::vector<Merge> merges_;
    std::map<Place, std::size_t> open_; // those of merges_ that go on in the next row
    Emu y_ = 0;                         // where the next row begins
    std::optional<BreakState> next_;    // see PlacedRows
    bool isCut_ = false;                // the page ends between rows
    bool isFirstForced_ = false;        // the first row does not fit on any page
};

const TableFlow::MergeStarts& TableFlow::startsOf(const Table& table, std::uint32_t row) {
    MergeStarts& starts = starts_[&table];
    if (starts.cells.empty() || row < starts.first) {
        starts = {};
        starts.first = row;
        while (isMergedUp(table, starts.first))
            --starts.first;
        starts.leaves = {0};
    }
    for (std::size_t next = starts.first + starts.cells.size(); next <= row; ++next) {
        Ref<RowLook> held[2];
        const RowPair rows = pairOf(table, static_cast<std::uint32_t>(next), held);
        std::vector<std::pair<std::uint32_t, std::uint32_t>> cells;
        for (std::size_t i = 0; i < table.rows[next]->cells.size(); ++i) {
            if (next == starts.first || !de::isMergedUp(rows, i)) {
                cells.emplace_back(static_cast<std::uint32_t>(next), static_cast<std::uint32_t>(i));
                continue;
            }
            const std::vector<Place>& above = rows.aboveLook->places;
            cells.push_back(starts.cells.back()[static_cast<std::size_t>(
                std::ranges::lower_bound(above, rows.belowLook->places[i]) - above.begin())]);
        }
        starts.cells.push_back(std::move(cells));
        starts.leaves.push_back(starts.leaves.back() + leavesIn(*table.rows[next]));
    }
    return starts;
}

std::optional<PlacedRows> TableFlow::placeMerged(const TableAt& table, std::uint32_t row, std::size_t leaf,
                                                 std::uint32_t notesBefore, const BreakState* from, Emu room,
                                                 bool mustPlace, bool isBelowRow) {
    return MergedRows(*this, table, row, leaf, notesBefore, from, room, mustPlace).place(isBelowRow);
}

} // namespace de
