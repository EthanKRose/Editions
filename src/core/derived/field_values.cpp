#include "core/derived/field_values.h"

#include "core/derived/field_instruction.h"
#include "core/derived/field_summary.h"
#include "core/derived/list_labels.h"
#include "core/derived/number_text.h"
#include "core/derived/paragraph_numbers.h"
#include "core/derived/visible_text.h"

#include <algorithm>
#include <cstddef>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <ranges>
#include <span>
#include <string_view>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace de {

namespace {

struct Entry {
    BlockId block;
    std::uint32_t offset = 0;
    FieldValue value;
};

} // namespace

struct FieldValues::State {
    std::vector<Entry> entries; // sorted by place

    // For the next version.
    std::vector<StorySummary> stories;
    Ref<StyleSheet> styles;
    Ref<Numbering> numbering;
    Ref<std::vector<ListLabel>> labels; // null: not needed
};

namespace {

using Pieces = std::vector<std::shared_ptr<const FieldSummary>>;
using Number = FieldUse::Number;

// Whether the labels are the same: they depend on nothing else.
bool haveSameLabels(const std::vector<StorySummary>& a, const std::vector<StorySummary>& b) {
    return std::ranges::equal(a, b, [](const StorySummary& one, const StorySummary& other) {
        return std::ranges::equal(one.pieces, other.pieces, [](const auto& piece, const auto& like) {
            return piece == like || piece->shape == like->shape;
        });
    });
}

// The bookmark of one or more Refs.
struct Target {
    static constexpr std::size_t none = static_cast<std::size_t>(-1);

    std::optional<Anchor> anchor; // empty: missing
    const Pieces* story = nullptr;
    std::size_t piece = 0, paragraph = 0; // where the anchor starts

    // Its visible text: each part with the use behind it whose value goes there, or `none` at the end.
    struct Part {
        std::u16string text;
        std::size_t use = none;
    };
    std::vector<Part> parts;
    bool isRead = false;     // to its end; else there was too much, and `parts` must not be shown
    bool isDeleted = false;  // all of it, and it is not empty
    bool hasContent = false; // that is neither deleted nor hidden, as far as it was read
    bool hasHidden = false;  // before any such content

    // Whether a Ref to it would show nothing but what somebody has hidden.
    bool isHidden() const { return isRead && hasHidden && !hasContent; }
    std::size_t circle = none; // the same number for all targets that hold each other
    std::optional<std::u16string> text;
};

// Computes the values of one version.
class Evaluator {
public:
    explicit Evaluator(const Document& document, const std::vector<StorySummary>& stories)
        : document_(document), stories_(stories), hidden_(document) {
        for (const StorySummary& story : stories)
            for (const auto& piece : story.pieces) {
                firstUse_.emplace(piece.get(), uses_.size());
                for (const FieldSummary::Place& place : piece->paragraphs)
                    for (std::size_t i = place.firstUse; i < place.lastUse; ++i)
                        uses_.push_back({&piece->uses[i], &place, place.paragraph->id, Target::none, {}});
            }
    }

    bool needsLabels() const {
        return std::ranges::any_of(uses_, [](const Use& use) { return use.field->number != Number::None; });
    }

    // `labels` may be null if none are needed.
    void run(const Ref<std::vector<ListLabel>>& labels) {
        count();
        findTargets();
        for (Target& target : targets_)
            if (const std::optional<Anchor> anchor = target.anchor)
                read(target, *anchor);
        findCircles();
        if (labels)
            giveNumbers(*labels);
        giveTexts();
    }

    std::vector<Entry> takeEntries();

private:
    struct Use {
        const FieldUse* field;
        const FieldSummary::Place* place;
        BlockId block;
        std::size_t target; // of a Ref, in targets_
        std::optional<FieldValue> value;
    };

    bool isText(const Use& use) const {
        return !use.field->isSeq && use.field->number == Number::None && use.field->isSupported &&
               targets_[use.target].anchor && !targets_[use.target].isDeleted;
    }

    // Takes from what all Refs together may read or show. False if there is not enough left.
    static bool take(std::uint64_t& left, std::uint64_t units) {
        if (units > left)
            return false;
        left -= units;
        return true;
    }

    void count() {
        std::size_t next = 0;
        for (const StorySummary& story : stories_) {
            std::unordered_map<std::u16string_view, std::uint32_t> counts;
            for (const auto& piece : story.pieces)
                for (const FieldUse& field : piece->uses) {
                    Use& use = uses_[next++];
                    if (!field.isSeq)
                        continue;
                    std::uint32_t& number = counts[field.name];
                    if (field.reset)
                        number = *field.reset;
                    else if (!field.isRepeat && number < std::numeric_limits<std::uint32_t>::max())
                        ++number;
                    if (!field.isSupported)
                        continue;
                    std::u16string text =
                        field.isHidden ? std::u16string() : numberText(number, field.format);
                    if (field.isLowerCase)
                        std::ranges::transform(text, text.begin(), lowerCase);
                    use.value = FieldValue{std::move(text), false};
                }
        }
    }

    void findTargets() {
        std::unordered_map<std::u16string_view, std::size_t> byName;
        for (Use& use : uses_) {
            if (use.field->isSeq)
                continue;
            const auto [found, isNew] = byName.try_emplace(use.field->name, targets_.size());
            if (isNew)
                targets_.emplace_back();
            use.target = found->second;
        }
        if (targets_.empty())
            return;
        findBookmarks(byName);

        std::unordered_map<BlockId, std::vector<Target*>> starts;
        for (Target& target : targets_)
            if (target.anchor)
                starts[target.anchor->start.block].push_back(&target);
        for (const StorySummary& story : stories_)
            for (std::size_t i = 0; i < story.pieces.size(); ++i)
                for (std::size_t j = 0; j < story.pieces[i]->paragraphs.size(); ++j)
                    if (const auto at = starts.find(story.pieces[i]->paragraphs[j].paragraph->id);
                        at != starts.end())
                        for (Target* target : at->second) {
                            target->story = &story.pieces;
                            target->piece = i;
                            target->paragraph = j;
                        }
    }

    // By the exact name, or else without regard to case. The first one wins.
    void findBookmarks(const std::unordered_map<std::u16string_view, std::size_t>& byName) {
        const AnchorTable& anchors = *document_.anchors;
        const auto each = [&anchors](const auto& visit) {
            for (std::size_t i = 0; i < anchors.size(); ++i)
                if (anchors.anchors()[i].kind == AnchorKind::Bookmark)
                    visit(anchors.anchors()[i], anchors.payload(i)->name);
        };
        each([&](const Anchor& anchor, const std::u16string& name) {
            if (const auto found = byName.find(name); found != byName.end())
                if (std::optional<Anchor>& target = targets_[found->second].anchor; !target)
                    target = anchor;
        });
        if (std::ranges::all_of(targets_, [](const Target& target) { return target.anchor.has_value(); }))
            return;
        std::unordered_map<std::u16string, Anchor> known;
        each([&](const Anchor& anchor, const std::u16string& name) {
            known.try_emplace(foldedName(name), anchor);
        });
        for (const auto& [name, index] : byName)
            if (!targets_[index].anchor)
                if (const auto found = known.find(foldedName(name)); found != known.end())
                    targets_[index].anchor = found->second;
    }

    // Finds out what is in the bookmark.
    void read(Target& target, const Anchor& anchor) {
        std::u16string text;
        bool isAnyDeleted = false;
        std::size_t j = target.paragraph;
        for (std::size_t i = target.piece; target.story && i < target.story->size(); ++i, j = 0) {
            const FieldSummary& piece = *(*target.story)[i];
            for (; j < piece.paragraphs.size(); ++j) {
                const FieldSummary::Place& place = piece.paragraphs[j];
                const Paragraph& paragraph = *place.paragraph;
                const std::uint32_t from = paragraph.id == anchor.start.block ? anchor.start.offset : 0;
                const bool isLast = paragraph.id == anchor.end.block;
                const auto to =
                    isLast ? anchor.end.offset : static_cast<std::uint32_t>(paragraph.text.size());
                const std::vector<Run>& runs = paragraph.runs;
                const auto first = std::ranges::upper_bound(runs, from, {}, &Run::end);
                const auto last =
                    from < to ? std::ranges::lower_bound(first, runs.end(), to, {}, &Run::end) + 1 : first;
                if (!take(toRead_, 1 + static_cast<std::uint64_t>(last - first)))
                    return;
                for (auto run = first; run != last && !target.hasContent; ++run) {
                    const bool isRunDeleted = place.isDeleted || (run->marks && run->marks->deleted);
                    const bool isRunHidden = isHidden(run->props, place);
                    isAnyDeleted = isAnyDeleted || isRunDeleted;
                    target.hasHidden = target.hasHidden || isRunHidden;
                    target.hasContent = !isRunDeleted && !isRunHidden;
                }
                if (!take(toRead_, to - from))
                    return;
                if (!place.isDeleted)
                    appendVisible(text, paragraph, place.place, hidden_, from, to,
                                  firstObject(piece, place, from),
                                  [&](std::uint32_t offset, const Field& field) -> std::u16string {
                                      const std::size_t use = find(piece, place, offset);
                                      if (use == Target::none) {
                                          const std::u16string& saved = savedOnce(field, place);
                                          toRead_ -= std::min<std::uint64_t>(toRead_, saved.size());
                                          return saved;
                                      }
                                      target.parts.push_back({std::move(text), use});
                                      text.clear();
                                      return {};
                                  });
                if (isLast) {
                    target.isRead = true;
                    target.isDeleted = isAnyDeleted && !target.hasContent;
                    target.parts.push_back({std::move(text), Target::none});
                    return;
                }
                const Ref<RevisionMarks>& mark = paragraph.mark.marks;
                if (!place.isDeleted && !(mark && mark->deleted) && !isHidden(paragraph.mark.props, place))
                    text += u'\n';
            }
        }
    }

    bool isHidden(const Ref<RunProps>& run, const FieldSummary::Place& place) {
        return hidden_.isHidden(run, place.paragraph->props, place.place);
    }
    std::u16string savedIn(const Field& field, const FieldSummary::Place& place) {
        return savedText(field, place.paragraph->props, place.place, hidden_);
    }
    // The same, read once however many bookmarks the field is in: a short one can take long to read.
    const std::u16string& savedOnce(const Field& field, const FieldSummary::Place& place) {
        const auto [found, isNew] = saved_.try_emplace({&field, &place});
        if (isNew)
            found->second = savedIn(field, place);
        return found->second;
    }

    // The index of the first object of the paragraph that is not before the offset.
    static std::size_t firstObject(const FieldSummary& piece, const FieldSummary::Place& place,
                                   std::uint32_t offset) {
        const auto all = std::span(piece.objects);
        const auto objects = all.subspan(place.firstObject, place.lastObject - place.firstObject);
        return static_cast<std::size_t>(std::ranges::lower_bound(objects, offset) - objects.begin());
    }

    // The field at the offset as an index in uses_, or `none`.
    std::size_t find(const FieldSummary& piece, const FieldSummary::Place& place,
                     std::uint32_t offset) const {
        const auto begin = piece.uses.begin();
        const auto last = begin + static_cast<std::ptrdiff_t>(place.lastUse);
        const auto found = std::ranges::lower_bound(begin + static_cast<std::ptrdiff_t>(place.firstUse), last,
                                                    offset, {}, &FieldUse::offset);
        if (found == last || found->offset != offset)
            return Target::none;
        return firstUse_.at(&piece) + static_cast<std::size_t>(found - begin);
    }

    // Tarjan's algorithm for strongly connected components, without recursion: a file can chain any number
    // of bookmarks. `order_` gets each target behind those whose text is in it.
    void findCircles() {
        struct Visit {
            std::size_t target, nextPart = 0;
        };
        std::vector<std::size_t> number(targets_.size(), Target::none), lowest(targets_.size());
        std::vector<std::size_t> open;
        std::vector<Visit> path;
        std::size_t next = 0;
        const auto enter = [&](std::size_t target) {
            number[target] = lowest[target] = next++;
            open.push_back(target);
            path.push_back({target});
        };
        for (std::size_t start = 0; start < targets_.size(); ++start) {
            if (number[start] == Target::none)
                enter(start);
            while (!path.empty()) {
                const std::size_t target = path.back().target;
                const std::vector<Target::Part>& parts = targets_[target].parts;
                if (path.back().nextPart < parts.size()) {
                    const std::size_t use = parts[path.back().nextPart++].use;
                    if (use == Target::none || !isText(uses_[use]))
                        continue;
                    const std::size_t held = uses_[use].target;
                    if (number[held] == Target::none)
                        enter(held);
                    else if (targets_[held].circle == Target::none) // still open
                        lowest[target] = std::min(lowest[target], number[held]);
                    continue;
                }
                path.pop_back();
                if (!path.empty())
                    lowest[path.back().target] = std::min(lowest[path.back().target], lowest[target]);
                if (lowest[target] != number[target])
                    continue;
                for (std::size_t last = Target::none; last != target;) {
                    last = open.back();
                    open.pop_back();
                    targets_[last].circle = number[target];
                    order_.push_back(last);
                }
            }
        }
    }

    void giveNumbers(const std::vector<ListLabel>& labels) {
        std::unordered_set<BlockId> asked;
        for (const Use& use : uses_)
            if (use.field->number != Number::None) {
                asked.insert(use.block);
                if (const std::optional<Anchor>& anchor = targets_[use.target].anchor)
                    asked.insert(anchor->start.block);
            }
        const ParagraphNumbers numbers(document_, stories_, labels, asked);
        for (Use& use : uses_)
            if (use.field->number != Number::None && use.field->isSupported)
                if (const Target& target = targets_[use.target];
                    target.anchor && (target.hasContent || (target.isRead && !target.isDeleted)))
                    use.value = FieldValue{
                        numbers.numberOf(target.anchor->start.block, use.block, use.field->number), false};
    }

    void giveTexts() {
        std::vector<bool> isInCircle(uses_.size());
        for (const std::size_t index : order_) {
            Target& target = targets_[index];
            if (!target.isRead) // missing, or there was too much
                continue;
            std::u16string text;
            bool isWhole = true;
            for (const Target::Part& part : target.parts) {
                text += part.text;
                if (part.use == Target::none)
                    continue;
                const Use& use = uses_[part.use];
                const std::optional<std::u16string>* other =
                    isText(use) ? &targets_[use.target].text : nullptr;
                if (other && targets_[use.target].circle == target.circle) {
                    isInCircle[part.use] = true;
                    other = nullptr;
                }
                const bool isHidden = !use.field->isSeq && targets_[use.target].isHidden();
                const std::u16string_view shown = isHidden          ? missingReference
                                                  : other && *other ? **other
                                                  : use.value ? use.value->text
                                                              : savedOnce(*use.field->field, *use.place);
                if (!take(toRead_, 1 + shown.size())) {
                    isWhole = false;
                    break;
                }
                text += shown;
            }
            while (!text.empty() && text.back() == u'\n') // the mark of the last paragraph is no text
                text.pop_back();
            if (isWhole)
                target.text = std::move(text);
        }
        for (std::size_t i = 0; i < uses_.size(); ++i) {
            Use& use = uses_[i];
            if (use.field->isSeq)
                continue;
            const Target& target = targets_[use.target];
            const bool isEmpty = target.text && target.text->empty() && !target.hasContent;
            if (!target.anchor || target.isDeleted || (use.field->number == Number::None && isEmpty))
                use.value = FieldValue{target.isHidden() ? std::u16string(missingReference)
                                                         : savedIn(*use.field->field, *use.place),
                                       true};
            else if (isText(use) && !isInCircle[i] && target.text && !target.text->empty() &&
                     take(toShow_, target.text->size()))
                use.value = FieldValue{*target.text, false};
        }
    }

    const Document& document_;
    const std::vector<StorySummary>& stories_;
    std::vector<Use> uses_; // of all stories, in document order
    std::unordered_map<const FieldSummary*, std::size_t> firstUse_;
    std::vector<Target> targets_;
    HiddenRuns hidden_;
    std::map<std::pair<const Field*, const FieldSummary::Place*>, std::u16string> saved_;
    std::vector<std::size_t> order_;
    std::uint64_t toRead_ = maxReferredText, toShow_ = maxReferredText;
};

std::vector<Entry> Evaluator::takeEntries() {
    std::vector<Entry> result;
    for (Use& use : uses_)
        if (use.value)
            result.push_back({use.block, use.field->offset, std::move(*use.value)});
    std::ranges::sort(result, {}, [](const auto& entry) { return std::pair{entry.block, entry.offset}; });
    return result;
}

} // namespace

const FieldValue* FieldValues::find(BlockId block, std::uint32_t offset) const {
    if (!state_)
        return nullptr;
    const std::pair place{block, offset};
    const auto found = std::ranges::lower_bound(
        state_->entries, place, {}, [](const Entry& entry) { return std::pair{entry.block, entry.offset}; });
    const bool isThere = found != state_->entries.end() && found->block == block && found->offset == offset;
    return isThere ? &found->value : nullptr;
}

bool FieldValues::hasLabelsOf(const FieldValues& other) const {
    return state_ && other.state_ && state_->styles == other.state_->styles &&
           state_->numbering == other.state_->numbering &&
           haveSameLabels(state_->stories, other.state_->stories);
}

FieldValues computeFieldValues(const Document& document, const FieldValues& previous) {
    static const FieldValues::State nothing;
    const FieldValues::State& old = previous.state_ ? *previous.state_ : nothing;
    FieldValues::State state;
    state.styles = document.styles;
    state.numbering = document.numbering;
    state.stories = summarize(document, old.stories);
    Evaluator evaluator(document, state.stories);
    if (evaluator.needsLabels()) {
        const bool isKnown = old.labels && old.styles == state.styles && old.numbering == state.numbering &&
                             haveSameLabels(old.stories, state.stories);
        state.labels = isKnown ? old.labels
                               : std::make_shared<const std::vector<ListLabel>>(computeListLabels(document));
    }
    evaluator.run(state.labels);
    state.entries = evaluator.takeEntries();
    FieldValues result;
    result.state_ = std::make_shared<const FieldValues::State>(std::move(state));
    return result;
}

} // namespace de
