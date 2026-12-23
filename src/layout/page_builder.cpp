#include "layout/page_builder.h"

#include "core/style/resolver.h"
#include "layout/line_breaker.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

namespace de {

namespace {

// The page of a section, before anything is on it. A size that makes no sense is that of Word, and margins
// that leave no room are none.
PageLayout emptyPage(const SectionProps& section) {
    const auto size = [](std::optional<Emu> asked, Emu usual) {
        return asked.value_or(0) > 0 ? limited(*asked) : usual;
    };
    const auto margin = [](std::optional<Emu> asked) { // a negative one is as wide, but ignores the header
        return std::abs(limited(asked.value_or(fromPoints(72)), -maxLength));
    };
    PageLayout page;
    page.width = size(section.pageWidth, fromPoints(612));
    page.height = size(section.pageHeight, fromPoints(792));
    const Emu left = margin(section.marginLeft) + limited(section.gutter.value_or(0));
    const Emu top = margin(section.marginTop);
    page.body.rect = {left, top, page.width - left - margin(section.marginRight),
                      page.height - top - margin(section.marginBottom)};
    if (page.body.rect.width <= 0) {
        page.body.rect.x = 0;
        page.body.rect.width = page.width;
    }
    if (page.body.rect.height <= 0) {
        page.body.rect.y = 0;
        page.body.rect.height = page.height;
    }
    return page;
}

// How many leaves at the front and at the back of a document are the same in both versions, for all that
// pages show of them. No leaf is in both counts.
struct Unchanged {
    std::size_t front = 0, back = 0;
};

class Comparison {
public:
    Comparison(const LayoutState& before, const LayoutState& after) : before_(before), after_(after) {}

    Unchanged run() {
        const std::vector<Leaf>&a = before_.leaves->all, &b = after_.leaves->all;
        const std::size_t count = std::min(a.size(), b.size());
        Unchanged result;
        if (before_.document.styles != after_.document.styles ||
            before_.document.settings->defaultTabStop != after_.document.settings->defaultTabStop)
            return result;
        while (result.front < count && isSame(a[result.front], b[result.front]))
            ++result.front;
        while (result.front + result.back < count &&
               isSame(a[a.size() - 1 - result.back], b[b.size() - 1 - result.back]))
            ++result.back;
        return result;
    }

private:
    bool isSame(const Leaf& a, const Leaf& b) {
        if (!a.paragraph != !b.paragraph || !(a.place == b.place) ||
            !isEqual(before_.leaves->sections[a.section], after_.leaves->sections[b.section]))
            return false;
        if (!a.paragraph)
            return a.opaque == b.opaque;
        return *a.paragraph == *b.paragraph && hasSameList(a) &&
               (!a.hasFields || hasSameValues(**a.paragraph));
    }

    // Whether the lists do the same to a paragraph that is the same.
    bool hasSameList(const Leaf& leaf) {
        const Paragraph& paragraph = **leaf.paragraph;
        if (before_.derived.labels != after_.derived.labels) {
            const ListLabel* a = before_.derived.label(paragraph.id);
            const ListLabel* b = after_.derived.label(paragraph.id);
            if (!a != !b || (a && !(*a == *b)))
                return false;
        }
        if (before_.document.numbering == after_.document.numbering)
            return true;
        const auto isSameIn = [&](const auto& resolve) {
            return isEqual(resolve(resolverBefore_, before_.document),
                           resolve(resolverAfter_, after_.document));
        };
        return isSameIn([&](StyleResolver& resolver, const Document& document) {
                   return resolver.paragraph(document, paragraph.props, leaf.place);
               }) &&
               isSameIn([&](StyleResolver& resolver, const Document& document) {
                   return resolver.label(document, paragraph.props, paragraph.mark.props, leaf.place);
               });
    }

    bool hasSameValues(const Paragraph& paragraph) const {
        for (std::uint32_t i = 0; i < paragraph.text.size(); ++i) {
            if (paragraph.text[i] != u'\uFFFC')
                continue;
            const FieldValue* a = before_.derived.value(paragraph.id, i);
            const FieldValue* b = after_.derived.value(paragraph.id, i);
            if (!a != !b || (a && *a != *b))
                return false;
        }
        return true;
    }

    const LayoutState &before_, &after_;
    StyleResolver resolverBefore_, resolverAfter_;
};

// A line of a leaf, or the end of the document.
struct Place {
    std::size_t leaf = 0, line = 0;
};

} // namespace

class LayoutJob::Builder {
public:
    Builder(const LayoutState& base, Document document, DerivedData derived, FlowCache& cache)
        : base_(base), cache_(cache) {
        state_.leaves = std::make_shared<const Leaves>(document);
        state_.document = std::move(document);
        state_.derived = std::move(derived);
        const Unchanged unchanged = Comparison(base_, state_).run();
        firstChange_ = unchanged.front;
        const std::size_t before = base_.leaves->all.size();
        backInBase_ = before - unchanged.back;
        back_ = leaves().size() - unchanged.back;

        const bool isSame = unchanged.front == before && unchanged.front == leaves().size();
        std::size_t kept = 0;
        while (kept < base_.pages.size() && (isSame || base_.reach[kept].seen < unchanged.front))
            ++kept;
        if (kept > 0) {
            take(0, kept, 0, 0);
        } else {
            const Place first{shownFrom(0), 0};
            begin(first, checkpointAt(first, true));
        }
    }

    const LayoutState& state() const { return state_; }
    std::size_t firstChange() const { return firstChange_; }

    bool step() {
        if (!state_.isComplete())
            placeLeaf();
        return !state_.isComplete();
    }

private:
    struct CountedFlow {
        Flow flow;
        std::uint32_t notesBefore = 0; // numbered ones before the item `next` of the content
        std::size_t next = 0;

        // Goes on to this offset: a paragraph over many pages is counted once, not once for each of them. A
        // box has no content.
        std::uint32_t countTo(std::uint32_t offset) {
            if (flow.content)
                for (; next < flow.content->items.size() && flow.content->items[next].offset < offset; ++next)
                    notesBefore += flow.content->items[next].isNumberedNote() ? 1U : 0U;
            return notesBefore;
        }
    };
    // The lines of one leaf on the page, from this one on.
    struct Piece {
        Place first;
        Emu y = 0; // in the body
        std::size_t lines = 0;
    };

    const std::vector<Leaf>& leaves() const { return state_.leaves->all; }

    bool isHidden(std::size_t leaf) {
        return cache_.isHidden(state_.document, state_.derived, leaves()[leaf]);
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
        seen_ = std::max(seen_, leaf);
        return leaf == count && isAny && !hasText_ ? count - 1 : leaf;
    }

    // Puts the next leaf, or what fits of it, on the page.
    void placeLeaf() {
        if (at_.leaf == leaves().size()) {
            endPage(at_, true);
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
        const Emu borderAbove = !isNew || isInBox ? 0 : roomOf(flow.props->borderTop.value_or(Border()));
        if (isNew && !isEmpty) {
            const ParagraphProps& upper = *flowOf(above).props;
            y_ += spaceBetween(&upper, *flow.props) + borderAbove +
                  (isInBox ? betweenOf(upper) : roomOf(upper.borderBottom.value_or(Border())));
        } else if (isNew) {
            y_ = borderAbove;
            if (page_.start.isAfterBreak)
                y_ += std::clamp<Emu>(height - lines.front()->height - borderAbove, 0,
                                      spaceBetween(nullptr, *flow.props));
        }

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
                endPage(lastBreak_.value_or(Place{at_.leaf, i}), false);
                return;
            }
            y_ += lines[i]->height;
            ++piece.lines;
            if (lines[i]->endsPage) {
                pieces_.push_back(piece);
                endPage(i + 1 < lines.size() ? Place{at_.leaf, i + 1} : Place{shownFrom(at_.leaf + 1), 0},
                        true);
                return;
            }
        }
        pieces_.push_back(piece);
        at_ = {shownFrom(at_.leaf + 1), 0};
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

    // The room of a border between two paragraphs, with its space on both sides.
    static Emu betweenOf(const ParagraphProps& props) {
        const Border border = props.borderBetween.value_or(Border());
        return 2 * roomOf(border) - thicknessOf(border);
    }

    // Whether the rules for keeping together let the page end before this line, which comes next and is not
    // the first of it.
    bool mayBreakBefore(const Place& place) {
        if (place.line == 0)
            return !flowOf(pieces_.back().first.leaf).props->keepWithNext.value_or(false);
        const Flow& flow = flowOf(place.leaf);
        constexpr std::size_t least = 2; // lines on each side
        const bool isControlled = flow.props->widowControl.value_or(false);
        return !flow.props->keepLinesTogether.value_or(false) &&
               (!isControlled || (place.line >= least && flow.layout->lines.size() - place.line >= least));
    }

    // Finishes the page with what is before `next`, and goes on there.
    void endPage(const Place& next, bool isBreak) {
        bool hasText = false;
        std::erase_if(pieces_, [&next](const Piece& piece) {
            return piece.first.leaf > next.leaf ||
                   (piece.first.leaf == next.leaf && piece.first.line >= next.line);
        });
        if (!pieces_.empty() && pieces_.back().first.leaf == next.leaf)
            pieces_.back().lines = std::min(pieces_.back().lines, next.line - pieces_.back().first.line);
        const std::vector<std::optional<ParagraphBox>> boxes = boxesOf(next);
        for (std::size_t i = 0; i < pieces_.size(); ++i) {
            const Piece& piece = pieces_[i];
            hasText = hasText || (flowOf(piece.first.leaf).content && !isHidden(piece.first.leaf));
            page_.items.push_back(
                {{page_.body.rect.x, page_.body.rect.y + piece.y}, fragmentOf(piece, boxes[i])});
        }
        page_.end = checkpointAt(next, isBreak);
        page_.end.isInBox =
            next.line == 0 && !pieces_.empty() && isJoined(pieces_.back().first.leaf, next.leaf);
        const Checkpoint start = page_.end;
        state_.pages.push_back(std::make_shared<const PageLayout>(std::move(page_)));
        state_.reach.push_back({next.leaf, std::max({at_.leaf, next.leaf, seen_}), hasText});
        hasText_ = hadText_ || hasText;
        while (firstFlow_ < next.leaf && !flows_.empty()) {
            flows_.pop_front();
            ++firstFlow_;
        }
        begin(next, start);
    }

    // The boxes of the pieces of a page that ends before `next`. Each reaches to the next one that shares it.
    std::vector<std::optional<ParagraphBox>> boxesOf(const Place& next) {
        std::vector<std::optional<ParagraphBox>> result(pieces_.size());
        std::optional<ParagraphBox> below;
        for (std::size_t i = pieces_.size(); i-- > 0;) { // from the end, as each needs to know the one below
            const std::optional<ParagraphBox> lower = std::exchange(below, std::nullopt);
            const Piece& piece = pieces_[i];
            const Flow& flow = flowOf(piece.first.leaf);
            if (!hasBox(*flow.props))
                continue;
            ParagraphBox box = sidesOf(*flow.props, page_.body.rect.width);
            const bool isFirst = i == 0;
            box.goesOn = isFirst ? piece.first.line > 0 || page_.start.isInBox
                                 : isJoined(pieces_[i - 1].first.leaf, piece.first.leaf);
            if (!box.goesOn) {
                box.top = flow.props->borderTop.value_or(Border());
                box.rect.y = -roomOf(box.top);
            } else if (isFirst) {
                box.rect.y = -piece.y; // from the top of the page on
            } else {
                box.top = flow.props->borderBetween.value_or(Border());
                box.rect.y = -roomOf(box.top);
            }
            Emu end = 0;
            for (std::size_t line = 0; line < piece.lines; ++line)
                end += flow.layout->lines[piece.first.line + line]->height;
            const bool isLast = i + 1 == pieces_.size();
            const bool isOpen = isLast
                                    ? piece.first.leaf == next.leaf || isJoined(piece.first.leaf, next.leaf)
                                    : lower && lower->goesOn;
            if (!isOpen) {
                box.bottom = flow.props->borderBottom.value_or(Border());
                end += roomOf(box.bottom);
            } else if (lower) {
                end = pieces_[i + 1].y - piece.y + lower->rect.y;
            }
            box.rect.height = end - box.rect.y;
            result[i] = below = box;
        }
        return result;
    }

    // Goes on here with the pages of the base, if one of them starts here and nothing changed behind it, or
    // else with a new page.
    void begin(const Place& next, const Checkpoint& start) {
        if (next.leaf >= back_ && next.leaf < leaves().size()) {
            const std::size_t leaf = next.leaf - back_ + backInBase_;
            const auto startOf = [this](std::size_t page) {
                return page > 0 ? base_.reach[page - 1].end : 0;
            };
            const auto isBehind = [&](std::size_t page) { // one paragraph can be on very many pages
                return startOf(page) < leaf ||
                       (startOf(page) == leaf && base_.pages[page]->start.offset < start.offset);
            };
            while (nextInBase_ < base_.pages.size() && isBehind(nextInBase_))
                ++nextInBase_;
            if (nextInBase_ < base_.pages.size() && base_.pages[nextInBase_]->start == start &&
                endsAlike(nextInBase_)) {
                take(nextInBase_, base_.pages.size(), backInBase_, back_);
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

    // Takes these pages of the base, and goes on behind them. Their leaf `from` in the base is `to` here.
    void take(std::size_t first, std::size_t last, std::size_t from, std::size_t to) {
        for (std::size_t i = first; i < last; ++i) {
            const LayoutState::Reach& reach = base_.reach[i];
            state_.pages.push_back(base_.pages[i]);
            state_.reach.push_back({reach.end - from + to, reach.seen - from + to, reach.hasText});
            hasText_ = hasText_ || reach.hasText;
        }
        const Checkpoint& start = state_.pages.back()->end;
        flows_.clear();
        firstFlow_ = state_.reach.back().end;
        notes_ = start.notesBefore;
        if (start.offset > 0) { // the leaf counts from its own start
            CountedFlow leaf;
            leaf.flow.content = cache_.content(state_.document, state_.derived, leaves()[firstFlow_]);
            notes_ -= leaf.countTo(start.offset);
        }
        startPage({firstFlow_, start.linesBefore}, start);
    }

    void startPage(const Place& next, const Checkpoint& start) {
        at_ = next;
        page_ = emptyPage(start.section ? *start.section : *emptyOf<SectionProps>());
        page_.start = start;
        pieces_.clear();
        lastBreak_.reset();
        y_ = 0;
        seen_ = 0;
        hadText_ = hasText_;
        if (flows_.empty()) // over hidden leaves, in which no notes count
            firstFlow_ = next.leaf;
    }

    Checkpoint checkpointAt(const Place& place, bool isAfterBreak) {
        Checkpoint result;
        result.isAfterBreak = isAfterBreak;
        result.notesBefore = notes_;
        if (place.leaf == leaves().size())
            return result;
        const Leaf& leaf = leaves()[place.leaf];
        result.block = leaf.id();
        result.section = state_.leaves->sections[leaf.section];
        if (firstFlow_ + flows_.size() <= place.leaf) // not reached yet, so notes_ counts up to it
            return result;
        CountedFlow& counted = flows_[place.leaf - firstFlow_];
        result.offset = counted.flow.layout->lines[place.line]->begin;
        result.linesBefore = static_cast<std::uint32_t>(place.line);
        result.notesBefore = counted.countTo(result.offset);
        return result;
    }

    Ref<Fragment> fragmentOf(const Piece& piece, const std::optional<ParagraphBox>& box) {
        const Flow& flow = flowOf(piece.first.leaf);
        Fragment result{leaves()[piece.first.leaf].id(),
                        flow.content ? flow.props : nullptr,
                        flow.content,
                        {},
                        flow.labelLook,
                        box};
        result.lines.reserve(piece.lines);
        Emu y = 0;
        for (std::size_t i = 0; i < piece.lines; ++i) {
            const Ref<Line>& line = flow.layout->lines[piece.first.line + i];
            result.lines.push_back({y, line});
            y += line->height;
        }
        return std::make_shared<const Fragment>(std::move(result));
    }

    // ---- Lines ----

    // The lines of a leaf of this page, or of the one behind them. They are kept until the page ends, since
    // they may go to the next one.
    const Flow& flowOf(std::size_t leaf) {
        while (leaf >= firstFlow_ + flows_.size()) { // hidden ones are passed over
            flows_.push_back({cache_.get(state_.document, state_.derived,
                                         leaves()[firstFlow_ + flows_.size()], page_.body.rect.width, notes_),
                              notes_});
            notes_ = CountedFlow(flows_.back()).countTo(0xFFFFFFFF);
        }
        return flows_[leaf - firstFlow_].flow;
    }

    const LayoutState base_;
    FlowCache& cache_;
    LayoutState state_;
    std::size_t firstChange_ = 0;
    std::size_t backInBase_ = 0, back_ = 0; // the first of the leaves at the back that are the same
    std::size_t nextInBase_ = 0;            // the pages before it start before the place that is reached

    std::deque<CountedFlow> flows_; // of the leaves from firstFlow_ on
    std::size_t firstFlow_ = 0;
    std::uint32_t notes_ = 0; // numbered ones in all leaves up to the last in flows_

    // The page being filled.
    PageLayout page_;
    std::vector<Piece> pieces_;
    Emu y_ = 0;                      // the end of the last line, in the body
    std::size_t seen_ = 0;           // the last leaf that was looked at to find the next one that shows
    bool hasText_ = false;           // a paragraph is not hidden on it so far, or on a page before it
    bool hadText_ = false;           // on one before it
    std::optional<Place> lastBreak_; // the last place on it where the rules let it end
    Place at_;                       // what comes next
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
