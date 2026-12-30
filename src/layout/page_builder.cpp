#include "layout/page_builder.h"

#include "layout/body_text.h"
#include "layout/column_fill.h"
#include "layout/comparison.h"
#include "layout/empty_page.h"
#include "layout/paragraph_box.h"
#include "layout/placed_floats.h"
#include "layout/running_stories.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <iterator>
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

// Between columns.
constexpr Border separator{BorderStyle::Single, 4, 0, {}};

} // namespace

class LayoutJob::Builder {
public:
    Builder(const LayoutState& base, Document document, DerivedData derived, FlowCache& cache)
        : base_(base), state_(withoutPages(std::move(document), std::move(derived))), text_(state_, cache),
          running_(base_, state_, cache) {
        const Unchanged unchanged = unchangedLeaves(base_, state_, text_.tables());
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
            const std::size_t first = text_.shownFrom(0);
            begin(first, text_.endPage({first}, true));
        }
    }

    const LayoutState& state() const { return state_; }
    std::size_t firstChange() const { return firstChange_; }

    bool step() {
        if (std::exchange(isBehindBlank_, false))
            begin(state_.reach.back().end, state_.pages.back()->end);
        else if (taking_ && !state_.isComplete())
            take();
        else if (balancing_)
            balance();
        else if (!state_.isComplete())
            fillOn();
        return !state_.isComplete();
    }

private:
    static LayoutState withoutPages(Document document, DerivedData derived) {
        LayoutState result;
        result.leaves = std::make_shared<const Leaves>(document);
        result.document = std::move(document);
        result.derived = std::move(derived);
        return result;
    }

    const std::vector<Leaf>& leaves() const { return state_.leaves->all; }

    // Places the next leaf in the last column, or begins the page again for a float that was found in it.
    void fillOn() {
        const bool goesOn = fills_.back().step();
        const std::vector<Exclusion> found = floats_.added();
        for (std::size_t i = 0; i < found.size() && floats_.canRestart(); ++i)
            if (isCovered(found[i])) {
                floats_.restart(i);
                restartPage();
                return;
            }
        floats_.accept();
        if (!goesOn)
            endColumn();
    }
    // Whether something is on the page there.
    bool isCovered(const Exclusion& part) const {
        const LineRoom room{{part}, 0, 0};
        const Rect& body = page_.body.rect;
        if (notesHeight_ > 0 &&
            room.below(body.y + body.height - notesHeight_, notesHeight_, body.x, body.x + body.width))
            return true;
        for (const PlacedFragment& item : page_.items)
            for (const PlacedLine& line : item.fragment->lines)
                if (room.below(item.origin.y + line.y, line.line->height, item.origin.x,
                               item.origin.x + item.width))
                    return true;
        return std::ranges::any_of(fills_, [&](const ColumnFill& each) { return each.isCoveredBy(part); });
    }
    void restartPage() {
        PageLayout again = emptyPageFrom(page_.start, role_);
        page_ = std::move(again);
        role_.last = role_.section;
        hasText_ = false;
        text_.hasText = hadText_;
        notes_.clear();
        notesHeight_ = 0;
        beginBand(pageStart_, 0);
    }

    // ---- Columns ----

    // The columns of a section on this page, below those that are there.
    void beginBand(const ColumnStart& start, Emu top) {
        bandTop_ = top;
        bandStart_ = start;
        section_ = text_.sectionOf(start.at.leaf);
        fills_.clear();
        fills_.push_back(fill(start, 0, bandRoom(), false));
    }
    // For text and notes, above the notes of the sections before.
    Emu bandRoom() const { return page_.body.rect.height - bandTop_ - notesHeight_; }

    ColumnFill fill(const ColumnStart& start, std::size_t column, Emu height, bool isTrial) {
        const bool isTop = page_.columns.empty();
        const ColumnSpan& span = text_.columnsOf(section_)[column];
        return {text_, floats_, start,
                ColumnRoom{span.width,
                           height,
                           bandRoom(),
                           isTop && !isTrial,
                           isTop && column == 0,
                           {span.x, page_.body.rect.y + bandTop_},
                           isTrial}};
    }

    void endColumn() {
        using Cause = ColumnEnd::Cause;
        if (goesOnBeside(fills_.back()) && fills_.size() < text_.columnsOf(section_).size()) {
            fills_.push_back(fill(fills_.back().end().next, fills_.size(), bandRoom(), false));
            return;
        }
        makeRoomAbove();
        const ColumnEnd end = fills_.back().end();
        if (end.cause == Cause::Section && isOnThisPage(text_.sectionOf(end.next.at.leaf))) {
            if (text_.columnsOf(section_).size() > 1)
                balancing_ = Balancing{0, highestText(fills_), 0};
            else
                endBand();
            return;
        }
        endLastBand();
    }
    // The section ends on this page, and another one can begin below it.
    void endBand() {
        const ColumnStart next = fills_.back().end().next;
        if (next.notes.isEmpty()) // those that are left come before the next section
            beginBand(next, placeBand(next.at.leaf));
        else
            endLastBand();
    }
    void endLastBand() {
        const ColumnEnd end = fills_.back().end();
        if (std::ranges::any_of(fills_, [](const ColumnFill& each) { return !each.isEmpty(); }))
            placeBand({});
        endPage(end.next);
    }
    // Whether the text behind this column belongs in the next one of the band. One that stays empty is too
    // low for what comes next, as are the others, but for one that is empty for a float.
    static bool goesOnBeside(const ColumnFill& column) {
        using Cause = ColumnEnd::Cause;
        const ColumnEnd& end = column.end();
        return end.cause == Cause::ColumnBreak ||
               (end.cause == Cause::Full && (!column.isEmpty() || column.isBlocked())) ||
               (end.next.ended && !column.isEmpty());
    }
    // Whether a section begins below the one before it. Its margins above and below count on the next page.
    bool isOnThisPage(std::size_t section) const {
        const SectionProps& props = *state_.leaves->sections[section];
        const PageLayout page = emptyPage(props);
        return props.start == SectionStart::Continuous && page.width == page_.width &&
               page.height == page_.height;
    }

    static Emu highestNotes(const std::vector<ColumnFill>& columns) {
        Emu result = 0;
        for (const ColumnFill& each : columns)
            result = std::max(result, each.notes().height());
        return result;
    }
    static Emu highestText(const std::vector<ColumnFill>& columns) {
        Emu result = 0;
        for (const ColumnFill& each : columns)
            result = std::max(result, each.height());
        return result;
    }
    // The notes of the sections before move up by the height of those of this one, which must not lift them
    // into the text of another of its columns. Then the columns are filled once more, with a limit for the
    // text and one for the notes that together leave no such place.
    // shortcut: floats stay, also if their lines go on to the next page then; the page would have to begin
    // again without them.
    void makeRoomAbove() {
        const Emu room = bandRoom(), notes = highestNotes(fills_);
        if (notesHeight_ > 0 && highestText(fills_) + notes > room)
            fills_ = filled(room - notes);
    }
    // The columns with no more text than this in each of them, and no more notes than the rest of the room.
    std::vector<ColumnFill> filled(Emu height) {
        std::vector<ColumnFill> result;
        do {
            result.push_back(
                fill(result.empty() ? bandStart_ : result.back().end().next, result.size(), height, true));
            while (result.back().step()) {
            }
        } while (goesOnBeside(result.back()) && result.size() < text_.columnsOf(section_).size());
        return result;
    }

    // Makes the columns of a section that ends on this page as low as they can be, by halving: one trial for
    // each call, with the lines that are known, and with no more trials than this. What does not fit in lower
    // columns stays as it is. Floats stay too. Then goes on below them, where there can be more room for
    // notes.
    void balance() {
        constexpr int mostTrials = 10;
        if (!balancing_)
            return;
        Balancing& now = *balancing_;
        if (now.trials == mostTrials || now.enough - now.tooLow <= 1) {
            balancing_.reset();
            endBand();
            return;
        }
        ++now.trials;
        const Emu height = now.tooLow + (now.enough - now.tooLow) / 2;
        std::vector<ColumnFill> columns = filled(height);
        const ColumnEnd& end = columns.back().end();
        if (end.cause == ColumnEnd::Cause::Section && end.next.notes.isEmpty()) {
            now.enough = std::min(height, highestText(columns));
            fills_ = std::move(columns);
        } else {
            now.tooLow = height;
        }
    }

    // Puts the columns on the page. Returns where a section below begins whose first leaf is `next`, if there
    // is one: then they are no higher than their text.
    Emu placeBand(std::optional<std::size_t> next) {
        const std::vector<ColumnSpan>& spans = text_.columnsOf(section_);
        const auto band = page_.columns.empty() ? 0 : page_.columns.back().band + 1;
        const Emu top = page_.body.rect.y + bandTop_;
        const Emu height = highestText(fills_), notes = highestNotes(fills_);
        Emu end = 0;
        for (const ColumnFill& each : fills_) {
            if (next)
                end = std::max(end, each.heightWithSpace(*next));
        }
        for (std::size_t i = 0; i < spans.size(); ++i) {
            if (i < fills_.size()) {
                fills_[i].putOn(page_, {spans[i].x, top}, static_cast<std::uint32_t>(page_.columns.size()));
                hasText_ = hasText_ || fills_[i].hasText();
                if (i > 0 && !fills_[i].isEmpty())
                    drawSeparator(spans[i - 1], spans[i], top, height);
            }
            const Emu own = notesHeight_ > 0 ? notes : i < fills_.size() ? fills_[i].notes().height() : 0;
            page_.columns.push_back(
                {{spans[i].x, top, spans[i].width, next ? height : std::max<Emu>(bandRoom() - own, 0)},
                 band});
        }
        role_.last = section_;
        std::vector<NoteArea> areas;
        areas.reserve(fills_.size());
        for (const ColumnFill& each : fills_)
            areas.push_back(each.notes());
        notes_.push_back({page_.columns.size() - spans.size(), std::move(areas)});
        notesHeight_ += notes;
        return bandTop_ + end;
    }

    void drawSeparator(const ColumnSpan& left, const ColumnSpan& right, Emu top, Emu height) {
        if (!state_.leaves->sections[section_]->columnSeparator.value_or(false))
            return;
        const Emu width = thicknessOf(separator), middle = (left.x + left.width + right.x) / 2;
        page_.lines.push_back({{middle - width / 2, top, width, height}, false, separator, {}});
    }

    // Puts the notes at the end of the body, those of each section above those of the next one.
    void placeNotes() {
        Emu above = notesHeight_;
        for (const BandNotes& band : notes_) {
            Emu highest = 0;
            for (const NoteArea& area : band.areas)
                highest = std::max(highest, area.height());
            above -= highest;
            const Emu end = page_.body.rect.y + page_.body.rect.height - above;
            for (std::size_t i = 0; i < band.areas.size(); ++i) {
                const std::size_t column = band.firstColumn + i;
                band.areas[i].putOn(page_, {page_.columns[column].rect.x, end - band.areas[i].height()},
                                    static_cast<std::uint32_t>(column));
            }
        }
        notes_.clear();
        notesHeight_ = 0;
    }

    // ---- Pages ----

    // Finishes the page, and goes on with the next one.
    void endPage(const ColumnStart& next) {
        const std::size_t leaf = next.at.leaf, seen = std::max(text_.seen(), leaf);
        page_.end = text_.endPage(next.at, next.isAfterBreak);
        page_.end.isInBox = next.isInBox;
        page_.end.notes = next.notes;
        if (leaf == leaves().size() && !next.notes.isEmpty())
            page_.end.section = state_.leaves->sections[text_.sectionOf(leaf)];
        placeNotes();
        floats_.putOn(page_);
        page_.end.floats = floats_.from(leaf, page_.end.offset);
        for (PlacedFloat& each : page_.floats)
            keepOnPage(each, page_);
        text_.hasText = hadText_ || hasText_;
        const Checkpoint start = page_.end;
        addPage(leaf, seen, hasText_);
        begin(leaf, start);
    }
    void addPage(std::size_t leaf, std::size_t seen, bool hasText) {
        RunningStories::place(page_, role_);
        state_.roles.push_back(role_);
        state_.pages.push_back(std::make_shared<const PageLayout>(std::move(page_)));
        state_.reach.push_back({leaf, seen, hasText});
    }

    // Goes on here with the pages of the base, if one of them starts here and nothing changed behind it, or
    // else with a new page.
    void begin(std::size_t first, const Checkpoint& start) {
        // Of cells that go on here, all of the text must be the same, from the first row on.
        if (first >= back_ && first < leaves().size() &&
            (!start.inside || state_.leaves->mergedUnitsOf(first).first >= back_)) {
            const std::size_t leaf = first - back_ + backInBase_;
            const auto startOf = [this](std::size_t page) {
                return page > 0 ? base_.reach[page - 1].end : 0;
            };
            const auto isBehind = [&](std::size_t page) { // one paragraph can be on very many pages
                return startOf(page) < leaf ||
                       (startOf(page) == leaf && base_.pages[page]->start.linesBefore < start.linesBefore);
            };
            while (nextInBase_ < base_.pages.size() && isBehind(nextInBase_))
                ++nextInBase_;
            std::size_t same = nextInBase_; // pages that have only floats begin where the next one does
            while (same < base_.pages.size() && startOf(same) == leaf &&
                   base_.pages[same]->start.floats != start.floats)
                ++same;
            if (same < base_.pages.size() && base_.pages[same]->start == start &&
                hasSameNotes(base_, state_, start.notes) && endsAlike(same)) {
                taking_ = Taking{same, base_.pages.size(), backInBase_, back_};
                take();
                return;
            }
        }
        startPage(first, start, false);
    }

    // Whether the pages of the base from this one on show a hidden paragraph at the end only if it shows
    // here.
    bool endsAlike(std::size_t page) const {
        const auto from = base_.reach.begin() + static_cast<std::ptrdiff_t>(page);
        const auto hasText = &LayoutState::Reach::hasText;
        return std::any_of(from, base_.reach.end(), std::mem_fn(hasText)) ||
               std::any_of(base_.reach.begin(), from, std::mem_fn(hasText)) == text_.hasText;
    }

    // Takes the pages of taking_, but of those with another header or footer than before only the first one:
    // the next step goes on. Behind them, or at one whose body has another size now, or that has or needs an
    // empty page before it only in one version, starts a new page.
    void take() {
        while (taking_) {
            Taking& taking = *taking_;
            if (taking.next == taking.end)
                break;
            const std::size_t i = taking.next;
            const LayoutState::Reach& reach = base_.reach[i];
            const LayoutState::Role& old = base_.roles[i];
            const std::size_t first =
                i > 0 ? base_.reach[i - 1].end - taking.from + taking.to : text_.shownFrom(0);
            LayoutState::Role role = roleAt(first, &old);
            Ref<PageLayout> page = base_.pages[i];
            if (role.isBlank != old.isBlank)
                break;
            role.last = role.section + (old.last - old.section);
            const bool isSame = role.header == old.header && role.footer == old.footer;
            if (!isSame) {
                PageLayout next = emptyPageFrom(page->start, role);
                if (next.body != page->body)
                    break;
                next.end = page->end;
                next.columns = page->columns;
                next.notes = page->notes;
                const auto takeBody = [](auto& to, const auto& all) {
                    std::ranges::copy_if(all, std::back_inserter(to), [](const auto& each) {
                        return each.region == RegionKind::Body || each.region == RegionKind::Note;
                    });
                };
                takeBody(next.items, page->items);
                takeBody(next.cells, page->cells);
                takeBody(next.lines, page->lines);
                takeBody(next.floats, page->floats);
                RunningStories::place(next, role);
                if (next != *page)
                    page = std::make_shared<const PageLayout>(std::move(next));
            }
            const std::size_t from = taking.from, to = taking.to;
            state_.pages.push_back(std::move(page));
            state_.reach.push_back({reach.end - from + to, reach.seen - from + to, reach.hasText});
            state_.roles.push_back(role);
            text_.hasText = text_.hasText || reach.hasText;
            ++taking.next;
            if (!isSame && taking.next < taking.end)
                return;
        }
        taking_.reset();
        if (state_.pages.empty()) {
            const std::size_t first = text_.shownFrom(0);
            startPage(first, text_.endPage({first}, true), false);
        } else {
            startPage(state_.reach.back().end, state_.pages.back()->end, true);
        }
    }

    // What the next page is, if it begins with this leaf. `old`: see RunningStories.
    LayoutState::Role roleAt(std::size_t leaf, const LayoutState::Role* old) {
        const std::size_t section = text_.sectionOf(leaf);
        return running_.roleOf(section, state_.roles.empty() ? nullptr : &state_.roles.back(), old);
    }

    static PageLayout emptyPageFrom(const Checkpoint& start, const LayoutState::Role& role) {
        PageLayout result = emptyPage(start.section ? *start.section : *emptyOf<SectionProps>());
        result.start = start;
        RunningStories::makeRoom(result, role);
        return result;
    }

    // `isResumed`: behind pages of the base.
    void startPage(std::size_t leaf, const Checkpoint& start, bool isResumed) {
        const Spot at = text_.startPage(start, leaf, isResumed);
        fills_.clear();
        if (state_.isComplete())
            return;
        const std::size_t index = state_.pages.size();
        role_ = roleAt(leaf, index < base_.roles.size() ? &base_.roles[index] : nullptr);
        page_ = emptyPageFrom(start, role_);
        if (role_.isBlank) {
            page_.end = start;
            addPage(leaf, leaf, false);
            isBehindBlank_ =
                true; // not at once: there can be thousands of them, each in the call of the last
            return;
        }
        hadText_ = text_.hasText;
        hasText_ = false;
        std::vector<std::pair<std::size_t, FloatId>> before;
        for (std::size_t next = leaf; const FloatId& id : start.floats) {
            while (next < leaves().size() && leaves()[next].id() != id.block)
                ++next;
            before.emplace_back(next, id);
        }
        floats_.begin(page_, std::move(before));
        pageStart_ = {at, start.isAfterBreak, start.isInBox, start.notes};
        beginBand(pageStart_, 0);
    }

    const LayoutState base_;
    LayoutState state_;
    std::size_t firstChange_ = 0;
    std::size_t backInBase_ = 0, back_ = 0; // the first of the leaves at the back that are the same
    std::size_t nextInBase_ = 0;            // the pages before it start before the place that is reached

    BodyText text_;
    RunningStories running_;
    std::optional<Taking> taking_;
    bool isBehindBlank_ = false; // an empty page was just added

    // The page being filled.
    PageLayout page_;
    LayoutState::Role role_;
    bool hasText_ = false; // a paragraph is not hidden on it, in the columns that are done
    bool hadText_ = false; // on one before it
    PageFloats floats_;
    ColumnStart pageStart_;

    // The columns being filled, of one section.
    std::size_t section_ = 0;
    Emu bandTop_ = 0; // in the body
    ColumnStart bandStart_;
    std::vector<ColumnFill> fills_; // the last one is not full yet
    // Heights of the band of which its text needs more, and which is enough.
    struct Balancing {
        Emu tooLow = 0, enough = 0;
        int trials = 0;
    };
    std::optional<Balancing> balancing_;

    // The notes of the sections that end on the page. They are put on it when it is known what comes below.
    struct BandNotes {
        std::size_t firstColumn = 0; // an index in PageLayout::columns
        std::vector<NoteArea> areas;
    };
    std::vector<BandNotes> notes_;
    Emu notesHeight_ = 0; // of all of them, one above the other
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
