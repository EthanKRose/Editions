#include "layout/page_builder.h"

#include "layout/comparison.h"
#include "layout/empty_page.h"
#include "layout/line_breaker.h"
#include "layout/paragraph_stack.h"
#include "layout/running_stories.h"
#include "layout/table_flow.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

// Pages of the base that go on in this version, from `next` up to `end`. The leaf `from` in the base is `to`
// here.
struct Taking {
    std::size_t next = 0, end = 0, from = 0, to = 0;
};

// A line of a leaf, or a row by its first leaf, or the end of the document.
struct Spot {
    std::size_t leaf = 0, line = 0; // of a row, how many lines of it are on earlier pages
    Ref<BreakState> inside = {};    // where a row goes on, or null
};

} // namespace

class LayoutJob::Builder {
public:
    Builder(const LayoutState& base, Document document, DerivedData derived, FlowCache& cache)
        : base_(base), cache_(cache), state_(withoutPages(std::move(document), std::move(derived))),
          tables_(state_, cache), running_(base_, state_, cache) {
        const Unchanged unchanged = unchangedLeaves(base_, state_, tables_);
        firstChange_ = unchanged.front;
        const std::size_t before = base_.leaves->all.size();
        backInBase_ = before - unchanged.back;
        back_ = leaves().size() - unchanged.back;

        const bool isSame = unchanged.front == before && unchanged.front == leaves().size();
        std::size_t kept = 0;
        while (kept < base_.pages.size() && (isSame || base_.reach[kept].seen < unchanged.front))
            ++kept;
        if (kept > 0) {
            taking_ = Taking{0, kept, 0, 0};
            take();
        } else {
            const Spot first{shownFrom(0)};
            begin(first, checkpointAt(first, true));
        }
    }

    const LayoutState& state() const { return state_; }
    std::size_t firstChange() const { return firstChange_; }

    bool step() {
        if (taking_ && !state_.isComplete())
            take();
        else if (!state_.isComplete())
            placeLeaf();
        return !state_.isComplete();
    }

private:
    struct CountedFlow {
        Flow flow;
        std::uint32_t notesBefore = 0; // numbered ones before the item `next` of the content
        std::size_t next = 0;

        // Goes on to this offset: a paragraph over many pages is counted once, not once for each of them. A
        // box and a row have no content.
        std::uint32_t countTo(std::uint32_t offset) {
            if (flow.content)
                for (; next < flow.content->items.size() && flow.content->items[next].offset < offset; ++next)
                    notesBefore += flow.content->items[next].isNumberedNote() ? 1U : 0U;
            return notesBefore;
        }
    };
    // The lines of one leaf on the page, or of rows of a table, from this place on.
    struct Piece {
        Spot first;
        Emu y = 0; // in the body
        std::size_t lines = 0;
        std::optional<PlacedRows> rows = {};
    };

    static LayoutState withoutPages(Document document, DerivedData derived) {
        LayoutState result;
        result.leaves = std::make_shared<const Leaves>(document);
        result.document = std::move(document);
        result.derived = std::move(derived);
        return result;
    }

    const std::vector<Leaf>& leaves() const { return state_.leaves->all; }

    // One in a table never is: its row has a line.
    bool isHidden(std::size_t leaf) {
        return !leaves()[leaf].place.table &&
               cache_.isHidden(state_.document, state_.derived, leaves()[leaf]);
    }

    // ---- Pages ----

    // The first leaf from this one on that is not hidden, or the end of the document. If no paragraph shows
    // before it, there is none that a caret could stand in, so the last one shows although it is hidden: an
    // empty line. It is the last leaf (SPEC 4.3, rule 1).
    std::size_t shownFrom(std::size_t leaf) {
        const std::size_t count = leaves().size();
        const bool isAny = leaf < count;
        while (leaf < count && isHidden(leaf))
            ++leaf;
        see(leaf);
        return leaf == count && isAny && !hasText_ ? count - 1 : leaf;
    }

    void see(std::size_t leaf) { seen_ = std::max(seen_, leaf); }

    // Puts the next leaf, or what fits of it, on the page.
    void placeLeaf() {
        if (at_.leaf == leaves().size()) {
            endPage(at_, true);
            return;
        }
        if (const LeafRow* row = state_.leaves->rowOf(at_.leaf)) {
            placeRow(*row);
            return;
        }
        const bool isEmpty = pieces_.empty(), isNew = at_.line == 0;
        const std::size_t above = isEmpty ? 0 : pieces_.back().first.leaf;
        // The section goes first: the lines of a leaf are made for the page that is being filled.
        if (isNew && !isEmpty &&
            (leaves()[at_.leaf].section != leaves()[above].section ||
             flowOf(at_.leaf).props->pageBreakBefore.value_or(false))) {
            endPage(at_, true);
            return;
        }
        const Flow& flow = flowOf(at_.leaf);
        hasText_ = hasText_ || flow.content;
        const std::vector<Ref<Line>>& lines = flow.layout->lines;
        const Emu height = page_.body.rect.height;
        const bool isInBox = isEmpty ? page_.start.isInBox : isNew && isJoined(above, at_.leaf);
        if (isNew && !isEmpty) {
            y_ += below_ + gapBetween(*flowOf(above).props, *flow.props, isInBox);
        } else if (isNew) {
            const Emu border = isInBox ? 0 : roomOf(flow.props->borderTop.value_or(Border()));
            y_ = border;
            if (page_.start.isAfterBreak)
                y_ += std::clamp<Emu>(height - lines.front()->height - border, 0,
                                      spaceBetween(nullptr, *flow.props));
        }
        below_ = 0;

        Piece piece{at_, y_, 0};
        for (std::size_t i = at_.line; i < lines.size(); ++i) {
            const bool hasLine = !isEmpty || piece.lines > 0;
            if (hasLine && mayBreakBefore({at_.leaf, i}))
                lastBreak_ = {at_.leaf, i};
            // Where the box ends, there must be room for its border.
            const Border below = flow.props->borderBottom.value_or(Border());
            const bool isEnd = below.style != BorderStyle::None && i + 1 == lines.size() &&
                               !isJoined(at_.leaf, shownFrom(at_.leaf + 1));
            if (hasLine && y_ + lines[i]->height + (isEnd ? roomOf(below) : 0) > height) {
                if (piece.lines > 0)
                    pieces_.push_back(piece);
                endPage(lastBreak_.value_or(Spot{at_.leaf, i}), false);
                return;
            }
            y_ += lines[i]->height;
            ++piece.lines;
            if (lines[i]->endsPage) {
                pieces_.push_back(piece);
                endPage(i + 1 < lines.size() ? Spot{at_.leaf, i + 1} : Spot{shownFrom(at_.leaf + 1)}, true);
                return;
            }
        }
        pieces_.push_back(piece);
        at_ = {shownFrom(at_.leaf + 1)};
    }

    // ---- Tables ----

    const TableAt& tableAt(std::size_t index) {
        if (!table_ || tableIndex_ != index) {
            Ref<std::vector<Emu>>& columns = state_.columns[index];
            if (!columns)
                columns = tables_.columnsOf(index);
            table_ = tables_.at(**state_.leaves->tables[index].table, columns);
            tableIndex_ = index;
        }
        return *table_;
    }

    // Puts the next row on the page with those merged into it, or what fits of it.
    void placeRow(const LeafRow& next) {
        const std::vector<LeafRow>& rows = state_.leaves->rows;
        const auto index = static_cast<std::size_t>(&next - rows.data());
        const auto row = static_cast<std::uint32_t>(index - state_.leaves->tables[next.table].firstRow);
        const bool isEmpty = pieces_.empty();
        const std::size_t above = isEmpty ? 0 : pieces_.back().first.leaf;
        if (!isEmpty && leaves()[at_.leaf].section != leaves()[above].section) {
            endPage(at_, true);
            return;
        }
        hasText_ = true;
        TableAt table = tableAt(next.table);
        if (isEmpty && header_)
            table.header = {static_cast<std::uint32_t>(header_->rows - 1), row};
        const std::uint32_t notes = countedOf(at_.leaf).notesBefore;
        const std::size_t count = table.table->rows.size();
        if (row == 0 && !at_.inside)
            notesBeforeTable_ = notes;
        const bool isBelowRow = !isEmpty && row > 0;
        if (isEmpty)
            y_ = header_ ? header_->height : 0;
        else if (!isBelowRow)
            y_ += below_ + gapBetween(*flowOf(above).props, *emptyOf<ParagraphProps>(), false);
        if (!isEmpty && mayBreakBefore(at_))
            lastBreak_ = at_;
        const auto place = [&](bool mustPlace) {
            std::optional<PlacedRows> result =
                tables_.place(table, row, at_.leaf, notes, at_.inside.get(), page_.body.rect.height - y_,
                              mustPlace, isBelowRow);
            // The row behind has a say in the border between them, so also in whether the last one fits.
            const std::size_t last = row + (result ? result->rows + (result->next ? 1 : 0) : 1);
            see(rows[index - row + std::min(last, count - 1)].first);
            return result;
        };
        std::optional<PlacedRows> placed = place(isEmpty && !header_);
        if (isEmpty && header_ &&
            (!placed || (placed->next && placed->rows == 0))) { // the row needs the room of the header
            header_.reset();
            table.header.reset();
            y_ = 0;
            placed = place(true);
        }
        if (!placed) {
            endPage(lastBreak_.value_or(at_), false);
            return;
        }
        const Emu y = std::exchange(y_, y_ + placed->height);
        const std::size_t lines = placed->lines, behind = index + placed->rows;
        below_ = placed->below;
        const std::optional<BreakState> rest = std::exchange(placed->next, {});
        pieces_.push_back({at_, y, lines, std::move(placed)});
        for (std::size_t i = index + 1; i < behind + (rest ? 1 : 0); ++i)
            countedOf(rows[i].first);
        if (rest)
            endPage({rows[behind].first, behind == index ? at_.line + lines : 0,
                     std::make_shared<const BreakState>(*rest)},
                    false);
        else
            at_ = {shownFrom(rows[behind - 1].end)};
    }

    // The header rows of the table for a page that starts in it behind them, if they take no more than half
    // of the page.
    std::optional<PlacedRows> headerFor(const Spot& next) {
        const LeafRow* first = next.leaf < leaves().size() ? state_.leaves->rowOf(next.leaf) : nullptr;
        if (!first)
            return {};
        const std::size_t firstRow = state_.leaves->tables[first->table].firstRow;
        const auto row = static_cast<std::uint32_t>(first - &state_.leaves->rows[firstRow]);
        const Table& table = **state_.leaves->tables[first->table].table;
        const std::uint32_t count = tables_.headersOf(table, row);
        if (count == 0 || count >= row + 1)
            return {};
        PlacedRows result;
        TableAt header = tableAt(first->table);
        header.end = count;
        std::uint32_t notes = notesBeforeTable_;
        while (result.rows < count) {
            const std::size_t leaf = state_.leaves->rows[firstRow + result.rows].first;
            const std::optional<PlacedRows> placed =
                tables_.place(header, static_cast<std::uint32_t>(result.rows), leaf, notes, nullptr,
                              page_.body.rect.height / 2 - result.height, false, result.rows > 0);
            if (!placed || placed->next)
                return {};
            append(result.content, placed->content, {0, result.height});
            result.height += placed->height;
            result.rows += placed->rows;
            notes += tables_.notesIn(leaf, state_.leaves->rows[firstRow + result.rows - 1].end);
        }
        std::erase_if(result.content.lines, [&result](const TableLine& line) { // the row below has them
            return line.isAcross && line.rect.y == result.height;
        });
        for (PlacedFragment& item : result.content.items)
            item.isRepeated = true;
        for (CellBox& cell : result.content.cells)
            cell.isRepeated = true;
        return result;
    }

    // Whether two leaves share one box, the second of which is the next one that shows, or the end.
    bool isJoined(std::size_t above, std::size_t below) {
        if (below >= leaves().size())
            return false;
        const Leaf &a = leaves()[above], &b = leaves()[below];
        return a.section == b.section && a.place == b.place &&
               isOneBox(*cache_.props(state_.document, a), *cache_.props(state_.document, b),
                        page_.body.rect.width);
    }

    // Whether the rules for keeping together let the page end before this line, which comes next and is not
    // the first of it.
    bool mayBreakBefore(const Spot& place) {
        if (place.line == 0)
            return !flowOf(pieces_.back().first.leaf).props->keepWithNext.value_or(false);
        const Flow& flow = flowOf(place.leaf);
        constexpr std::size_t least = 2; // lines on each side
        const bool isControlled = flow.props->widowControl.value_or(false);
        return !flow.props->keepLinesTogether.value_or(false) &&
               (!isControlled || (place.line >= least && flow.layout->lines.size() - place.line >= least));
    }

    // Finishes the page with what is before `next`, and goes on there.
    void endPage(const Spot& next, bool isBreak) {
        std::erase_if(pieces_, [&next](const Piece& piece) {
            return piece.first.leaf > next.leaf ||
                   (piece.first.leaf == next.leaf && piece.first.line >= next.line);
        });
        if (!pieces_.empty() && pieces_.back().first.leaf == next.leaf)
            pieces_.back().lines = std::min(pieces_.back().lines, next.line - pieces_.back().first.line);
        putOnPage(next);
        page_.end = checkpointAt(next, isBreak);
        page_.end.isInBox =
            next.line == 0 && !pieces_.empty() && isJoined(pieces_.back().first.leaf, next.leaf);
        const bool hasText = std::ranges::any_of(pieces_, [this](const Piece& piece) {
            return piece.rows || (flowOf(piece.first.leaf).content && !isHidden(piece.first.leaf));
        });
        const Checkpoint start = page_.end;
        RunningStories::place(page_, role_);
        state_.roles.push_back(role_);
        state_.pages.push_back(std::make_shared<const PageLayout>(std::move(page_)));
        state_.reach.push_back({next.leaf, std::max({at_.leaf, next.leaf, seen_}), hasText});
        hasText_ = hadText_ || hasText;
        flows_.erase(flows_.begin(), flows_.lower_bound(next.leaf));
        begin(next, start);
    }

    // The pieces of a page that ends before `next`.
    void putOnPage(const Spot& next) {
        std::vector<StackedLines> stack;
        stack.reserve(pieces_.size());
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const Piece& piece = pieces_[i];
            const std::size_t below = i + 1 < pieces_.size() ? pieces_[i + 1].first.leaf : next.leaf;
            stack.push_back({piece.rows ? nullptr : &flowOf(piece.first.leaf), piece.first.line, piece.lines,
                             piece.y, below > piece.first.leaf && isJoined(piece.first.leaf, below)});
        }
        const Rect& body = page_.body.rect;
        const std::vector<std::optional<ParagraphBox>> boxes =
            boxesOf(stack, body.width, page_.start.isInBox,
                    !pieces_.empty() && pieces_.back().first.leaf == next.leaf);
        if (header_ && !pieces_.empty())
            append(page_, header_->content, {body.x, body.y});
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const Piece& piece = pieces_[i];
            const Point corner{body.x, body.y + piece.y};
            if (piece.rows)
                append(page_, piece.rows->content, corner);
            else
                page_.items.push_back(
                    {corner, fragmentOf(leaves()[piece.first.leaf].id(), stack[i], boxes[i]), body.width});
        }
    }

    // Goes on here with the pages of the base, if one of them starts here and nothing changed behind it, or
    // else with a new page.
    void begin(const Spot& next, const Checkpoint& start) {
        // Of cells that go on here, all of the text must be the same, from the first row on.
        if (next.leaf >= back_ && next.leaf < leaves().size() &&
            (!next.inside || state_.leaves->mergedUnitsOf(next.leaf).first >= back_)) {
            const std::size_t leaf = next.leaf - back_ + backInBase_;
            const auto startOf = [this](std::size_t page) {
                return page > 0 ? base_.reach[page - 1].end : 0;
            };
            const auto isBehind = [&](std::size_t page) { // one paragraph can be on very many pages
                return startOf(page) < leaf ||
                       (startOf(page) == leaf && base_.pages[page]->start.linesBefore < start.linesBefore);
            };
            while (nextInBase_ < base_.pages.size() && isBehind(nextInBase_))
                ++nextInBase_;
            if (nextInBase_ < base_.pages.size() && base_.pages[nextInBase_]->start == start &&
                endsAlike(nextInBase_)) {
                taking_ = Taking{nextInBase_, base_.pages.size(), backInBase_, back_};
                take();
                return;
            }
        }
        startPage(next, start);
    }

    // Whether the pages of the base from this one on show a hidden paragraph at the end only if it shows
    // here.
    bool endsAlike(std::size_t page) const {
        const auto from = base_.reach.begin() + static_cast<std::ptrdiff_t>(page);
        const auto hasText = &LayoutState::Reach::hasText;
        return std::any_of(from, base_.reach.end(), std::mem_fn(hasText)) ||
               std::any_of(base_.reach.begin(), from, std::mem_fn(hasText)) == hasText_;
    }

    // Takes the pages of taking_, but of those with another header or footer than before only the first one:
    // the next step goes on. Behind them, or at one whose body has another size now, starts a new page.
    void take() {
        while (taking_) {
            Taking& taking = *taking_;
            if (taking.next == taking.end)
                break;
            const std::size_t i = taking.next;
            const LayoutState::Reach& reach = base_.reach[i];
            const LayoutState::Role& old = base_.roles[i];
            const std::size_t first = i > 0 ? base_.reach[i - 1].end - taking.from + taking.to : shownFrom(0);
            const LayoutState::Role role = roleAt(first, &old);
            const bool isSame = role.header == old.header && role.footer == old.footer;
            Ref<PageLayout> page = base_.pages[i];
            if (!isSame) {
                PageLayout next = emptyPageFrom(page->start, role);
                if (next.body != page->body)
                    break;
                next.end = page->end;
                const auto takeBody = [](auto& to, const auto& all) {
                    std::ranges::copy_if(all, std::back_inserter(to),
                                         [](const auto& each) { return each.region == RegionKind::Body; });
                };
                takeBody(next.items, page->items);
                takeBody(next.cells, page->cells);
                takeBody(next.lines, page->lines);
                RunningStories::place(next, role);
                if (next != *page)
                    page = std::make_shared<const PageLayout>(std::move(next));
            }
            const std::size_t from = taking.from, to = taking.to;
            state_.pages.push_back(std::move(page));
            state_.reach.push_back({reach.end - from + to, reach.seen - from + to, reach.hasText});
            state_.roles.push_back(role);
            hasText_ = hasText_ || reach.hasText;
            ++taking.next;
            if (!isSame && taking.next < taking.end)
                return;
        }
        taking_.reset();
        if (state_.pages.empty()) {
            const Spot first{shownFrom(0)};
            startPage(first, checkpointAt(first, true));
            return;
        }
        const Checkpoint& start = state_.pages.back()->end;
        const std::size_t leaf = state_.reach.back().end;
        flows_.clear();
        notes_ = start.notesBefore;
        notesBeforeTable_ = start.notesBeforeTable;
        if (start.offset > 0) { // the leaf counts from its own start
            CountedFlow counted;
            counted.flow.content = cache_.content(state_.document, state_.derived, leaves()[leaf]);
            notes_ -= counted.countTo(start.offset);
        }
        startPage({leaf, start.linesBefore, start.inside}, start);
    }

    // What the next page is, if it begins with this leaf. `old`: see RunningStories.
    LayoutState::Role roleAt(std::size_t leaf, const LayoutState::Role* old) {
        const std::size_t section =
            leaf < leaves().size() ? leaves()[leaf].section : state_.leaves->sections.size() - 1;
        return running_.roleOf(section, state_.roles.empty() ? nullptr : &state_.roles.back(), old);
    }

    static PageLayout emptyPageFrom(const Checkpoint& start, const LayoutState::Role& role) {
        PageLayout result = emptyPage(start.section ? *start.section : *emptyOf<SectionProps>());
        result.start = start;
        RunningStories::makeRoom(result, role);
        return result;
    }

    void startPage(const Spot& next, const Checkpoint& start) {
        at_ = next;
        const std::size_t index = state_.pages.size();
        role_ = state_.isComplete()
                    ? LayoutState::Role()
                    : roleAt(next.leaf, index < base_.roles.size() ? &base_.roles[index] : nullptr);
        page_ = emptyPageFrom(start, role_);
        pieces_.clear();
        lastBreak_.reset();
        y_ = below_ = 0;
        seen_ = 0;
        hadText_ = hasText_;
        header_ = headerFor(next);
    }

    Checkpoint checkpointAt(const Spot& place, bool isAfterBreak) {
        Checkpoint result;
        result.isAfterBreak = isAfterBreak;
        result.notesBefore = notes_;
        if (place.leaf == leaves().size())
            return result;
        const Leaf& leaf = leaves()[place.leaf];
        result.block = leaf.id();
        result.section = state_.leaves->sections[leaf.section];
        const LeafRow* row = state_.leaves->rowOf(place.leaf);
        if (row && (place.inside || place.leaf > state_.leaves->tables[row->table].first))
            result.notesBeforeTable = notesBeforeTable_;
        const auto counted = flows_.find(place.leaf);
        if (counted == flows_.end()) // not reached yet, so notes_ counts up to it
            return result;
        result.linesBefore = static_cast<std::uint32_t>(place.line);
        result.inside = place.inside;
        if (!row)
            result.offset = counted->second.flow.layout->lines[place.line]->begin;
        result.notesBefore = counted->second.countTo(result.offset);
        return result;
    }

    // ---- Lines ----

    // The lines of a leaf of this page, or of the one behind them; none for a row, which stands for its
    // leaves. They are kept until the page ends, since they may go to the next one. Asked for the first time
    // in the order of the text.
    CountedFlow& countedOf(std::size_t leaf) {
        const auto found = flows_.find(leaf);
        if (found != flows_.end())
            return found->second;
        CountedFlow counted{{emptyOf<ParagraphProps>(), nullptr, nullptr}, notes_};
        if (const LeafRow* row = state_.leaves->rowOf(leaf)) {
            notes_ += tables_.notesIn(row->first, row->end);
        } else {
            counted.flow =
                cache_.get(state_.document, state_.derived, leaves()[leaf], page_.body.rect.width, notes_);
            notes_ = CountedFlow(counted).countTo(0xFFFFFFFF);
        }
        return flows_.emplace(leaf, std::move(counted)).first->second;
    }
    const Flow& flowOf(std::size_t leaf) { return countedOf(leaf).flow; }

    const LayoutState base_;
    FlowCache& cache_;
    LayoutState state_;
    std::size_t firstChange_ = 0;
    std::size_t backInBase_ = 0, back_ = 0; // the first of the leaves at the back that are the same
    std::size_t nextInBase_ = 0;            // the pages before it start before the place that is reached

    std::map<std::size_t, CountedFlow> flows_; // by leaf; hidden ones, which have no notes, are missing
    std::uint32_t notes_ = 0;                  // numbered ones in all leaves up to the last in flows_
    std::uint32_t notesBeforeTable_ = 0;       // the one that at_ is in
    TableFlow tables_;
    std::optional<TableAt> table_; // the last one that was asked for
    std::size_t tableIndex_ = 0;

    RunningStories running_;
    std::optional<Taking> taking_;

    // The page being filled.
    PageLayout page_;
    LayoutState::Role role_;
    std::vector<Piece> pieces_;
    std::optional<PlacedRows> header_; // repeated at the top, for the rows that come next
    Emu y_ = 0;                        // the end of the last line, in the body
    Emu below_ = 0;                    // how far the lines at the end of a table reach over that
    std::size_t seen_ = 0;             // the last leaf that was looked at to find the next one that shows
    bool hasText_ = false;             // a paragraph is not hidden on it so far, or on a page before it
    bool hadText_ = false;             // on one before it
    std::optional<Spot> lastBreak_;    // the last place on it where the rules let it end
    Spot at_;                          // what comes next
};

LayoutJob::LayoutJob(const LayoutState& base, Document document, DerivedData derived, FlowCache& cache)
    : builder_(std::make_unique<Builder>(base, std::move(document), std::move(derived), cache)) {}
LayoutJob::~LayoutJob() = default;
bool LayoutJob::step() { return builder_->step(); }
const LayoutState& LayoutJob::state() const { return builder_->state(); }
std::size_t LayoutJob::firstChange() const { return builder_->firstChange(); }

LayoutState layoutAll(const Document& document, const DerivedData& derived, TextShaper& shaper) {
    FlowCache cache(shaper);
    LayoutJob job({}, document, derived, cache);
    while (job.step()) {
    }
    return job.state();
}

} // namespace de
