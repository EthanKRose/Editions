#include "layout/page_builder.h"

#include "layout/body_text.h"
#include "layout/column_fill.h"
#include "layout/comparison.h"
#include "layout/empty_page.h"
#include "layout/paragraph_box.h"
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
        if (behindBlank_)
            begin(*std::exchange(behindBlank_, std::nullopt), state_.pages.back()->end);
        else if (taking_ && !state_.isComplete())
            take();
        else if (!state_.isComplete() && !fills_.back().step())
            endColumn();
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

    // ---- Columns ----

    // The columns of a section on this page, below those that are there.
    void beginBand(const ColumnStart& start, Emu top) {
        bandTop_ = top;
        bandStart_ = start;
        section_ = start.at.leaf < leaves().size() ? text_.sectionOf(start.at.leaf)
                                                   : state_.leaves->sections.size() - 1;
        fills_.clear();
        fills_.push_back(fill(start, 0, bandRoom(), false));
    }
    Emu bandRoom() const { return page_.body.rect.height - bandTop_; }

    ColumnFill fill(const ColumnStart& start, std::size_t column, Emu height, bool isTrial) {
        const bool isOnTop = page_.columns.empty() && !isTrial;
        return {text_, start,
                ColumnRoom{text_.columnsOf(section_)[column].width, height, bandRoom(), isOnTop,
                           isOnTop && column == 0}};
    }

    void endColumn() {
        using Cause = ColumnEnd::Cause;
        const ColumnEnd end = fills_.back().end();
        if (goesOnBeside(fills_.back()) && fills_.size() < text_.columnsOf(section_).size()) {
            fills_.push_back(fill(end.next, fills_.size(), bandRoom(), false));
            return;
        }
        if (end.cause == Cause::Section && isOnThisPage(text_.sectionOf(end.next.at.leaf))) {
            balance();
            const Emu top = placeBand(end.next.at.leaf);
            beginBand(end.next, top);
            return;
        }
        if (!fills_.front().isEmpty())
            placeBand({});
        endPage(end.next);
    }
    // Whether the text behind this column belongs in the next one of the band. One that stays empty is too
    // low for what comes next, as are the others.
    static bool goesOnBeside(const ColumnFill& column) {
        return column.end().cause == ColumnEnd::Cause::ColumnBreak ||
               (column.end().cause == ColumnEnd::Cause::Full && !column.isEmpty());
    }
    // Whether a section begins below the one before it. Its margins above and below count on the next page.
    bool isOnThisPage(std::size_t section) const {
        const SectionProps& props = *state_.leaves->sections[section];
        const PageLayout page = emptyPage(props);
        return props.start == SectionStart::Continuous && page.width == page_.width &&
               page.height == page_.height;
    }

    // Makes the columns of a section that ends on this page as low as they can be: by halving, with the
    // lines that are known, and with no more trials than this. What does not fit in lower columns stays as it
    // is.
    void balance() {
        constexpr int mostTrials = 10;
        const std::size_t count = text_.columnsOf(section_).size();
        if (count == 1)
            return;
        const auto heightOf = [](const std::vector<ColumnFill>& columns) {
            Emu result = 0;
            for (const ColumnFill& each : columns)
                result = std::max(result, each.height());
            return result;
        };
        Emu tooLow = 0, enough = heightOf(fills_);
        for (int trial = 0; trial < mostTrials && enough - tooLow > 1; ++trial) {
            const Emu height = tooLow + (enough - tooLow) / 2;
            std::vector<ColumnFill> columns;
            do {
                columns.push_back(fill(columns.empty() ? bandStart_ : columns.back().end().next,
                                       columns.size(), height, true));
                while (columns.back().step()) {
                }
            } while (goesOnBeside(columns.back()) && columns.size() < count);
            if (columns.back().end().cause == ColumnEnd::Cause::Section) {
                enough = std::min(height, heightOf(columns));
                fills_ = std::move(columns);
            } else {
                tooLow = height;
            }
        }
    }

    // Puts the columns on the page. Returns where a section below begins whose first leaf is `next`, if there
    // is one: then they are no higher than their text.
    Emu placeBand(std::optional<std::size_t> next) {
        const std::vector<ColumnSpan>& spans = text_.columnsOf(section_);
        const auto band = page_.columns.empty() ? 0 : page_.columns.back().band + 1;
        const Emu top = page_.body.rect.y + bandTop_;
        Emu height = 0, end = 0;
        for (const ColumnFill& each : fills_) {
            height = std::max(height, each.height());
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
            page_.columns.push_back({{spans[i].x, top, spans[i].width, next ? height : bandRoom()}, band});
        }
        role_.last = section_;
        return bandTop_ + end;
    }

    void drawSeparator(const ColumnSpan& left, const ColumnSpan& right, Emu top, Emu height) {
        if (!state_.leaves->sections[section_]->columnSeparator.value_or(false))
            return;
        const Emu width = thicknessOf(separator), middle = (left.x + left.width + right.x) / 2;
        page_.lines.push_back({{middle - width / 2, top, width, height}, false, separator, {}});
    }

    // ---- Pages ----

    // Finishes the page, and goes on with the next one.
    void endPage(const ColumnStart& next) {
        const std::size_t leaf = next.at.leaf, seen = std::max(text_.seen(), leaf);
        page_.end = text_.endPage(next.at, next.isAfterBreak);
        page_.end.isInBox = next.isInBox;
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
        if (first >= back_ && first < leaves().size()) {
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
            if (nextInBase_ < base_.pages.size() && base_.pages[nextInBase_]->start == start &&
                endsAlike(nextInBase_)) {
                taking_ = Taking{nextInBase_, base_.pages.size(), backInBase_, back_};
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
        const std::size_t section =
            leaf < leaves().size() ? text_.sectionOf(leaf) : state_.leaves->sections.size() - 1;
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
            behindBlank_ = leaf; // not at once: there can be thousands of them, each in the call of the last
            return;
        }
        hadText_ = text_.hasText;
        hasText_ = false;
        beginBand({at, start.isAfterBreak, start.isInBox}, 0);
    }

    const LayoutState base_;
    LayoutState state_;
    std::size_t firstChange_ = 0;
    std::size_t backInBase_ = 0, back_ = 0; // the first of the leaves at the back that are the same
    std::size_t nextInBase_ = 0;            // the pages before it start before the place that is reached

    BodyText text_;
    RunningStories running_;
    std::optional<Taking> taking_;
    std::optional<std::size_t> behindBlank_; // the leaf that goes on behind an empty page that was just added

    // The page being filled.
    PageLayout page_;
    LayoutState::Role role_;
    bool hasText_ = false; // a paragraph is not hidden on it, in the columns that are done
    bool hadText_ = false; // on one before it

    // The columns being filled, of one section.
    std::size_t section_ = 0;
    Emu bandTop_ = 0; // in the body
    ColumnStart bandStart_;
    std::vector<ColumnFill> fills_; // the last one is not full yet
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
