#include "core/edit/editor.h"

#include "core/edit/block_path.h"
#include "core/model/validate.h"
#include "core/model/walk.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <new>
#include <string>
#include <type_traits>
#include <utility>
#include <variant>

namespace de {

namespace {

// --- IDs of the initial document

void skipMarks(IdSource& ids, const Ref<RevisionMarks>& marks) {
    if (!marks)
        return;
    for (const std::optional<ChangeMark>* change : {&marks->inserted, &marks->deleted})
        if (*change && (*change)->move)
            ids.skip(*(*change)->move);
}

void skipContent(IdSource& ids, const std::vector<Run>& runs, const std::vector<InlineObject>& objects) {
    for (const Run& run : runs)
        skipMarks(ids, run.marks);
    for (const InlineObject& object : objects) {
        if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object))
            ids.skip((*opaque)->pair);
        else if (const auto* field = std::get_if<Ref<Field>>(&object))
            skipContent(ids, (*field)->cached.runs, (*field)->cached.objects);
    }
}

void skipBlocks(IdSource& ids, const BlockList& blocks) {
    for (const Block& child : blocks) {
        std::visit(
            [&ids](const auto& node) {
                using Node = std::remove_cvref_t<decltype(*node)>;
                ids.skip(node->id);
                if constexpr (std::is_same_v<Node, Paragraph>) {
                    skipContent(ids, node->runs, node->objects);
                    skipMarks(ids, node->mark.marks);
                } else if constexpr (std::is_same_v<Node, Table>) {
                    for (const Ref<Row>& row : node->rows) {
                        ids.skip(row->id);
                        skipMarks(ids, row->marks);
                        for (const Ref<Cell>& cell : row->cells) {
                            ids.skip(cell->id);
                            skipMarks(ids, cell->marks);
                            skipBlocks(ids, cell->children);
                        }
                    }
                } else if constexpr (!std::is_same_v<Node, OpaqueBlock>) {
                    skipBlocks(ids, node->children);
                }
            },
            child);
    }
}

void skipUsed(IdSource& ids, const Document& document) {
    for (const Ref<Story>& story : document.stories->all()) {
        ids.skip(story->id);
        skipBlocks(ids, story->blocks);
    }
    for (const Anchor& anchor : document.anchors->anchors())
        ids.skip(anchor.id);
    for (const Comment& comment : document.comments->all())
        ids.skip(comment.id);
    for (const AbstractNumbering& each : document.numbering->abstracts)
        ids.skip(each.id);
    for (const NumberingInstance& each : document.numbering->instances) {
        ids.skip(each.id);
        ids.skip(each.abstractId);
    }
}

// --- Selection

// A paragraph and the story it is in. No paragraph: the block is not one, or is not there.
struct Place {
    const Paragraph* paragraph = nullptr; // held by the document
    StoryId story;
};

Place placeOf(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    if (!path)
        return {};
    const auto* paragraph = std::get_if<Ref<Paragraph>>(&path->levels.front().node);
    return {paragraph ? paragraph->get() : nullptr, path->story->id};
}

// The places of both ends. One block is looked up once: this runs on every keystroke.
std::pair<Place, Place> placesOf(const Document& document, const Selection& selection) {
    const Place anchor = placeOf(document, selection.anchor.block);
    return {anchor, selection.head.block == selection.anchor.block ? anchor
                                                                   : placeOf(document, selection.head.block)};
}

Position bodyStart(const Document& document) {
    BlockId first;
    if (const Ref<Story> body = document.stories->body()) {
        walk(body->blocks, [&first](BlockId id, const Paragraph* paragraph) {
            if (paragraph && first == BlockId{})
                first = id;
        });
    }
    return {first, 0};
}

bool fits(const Place& place, Position position) {
    return place.paragraph && position.offset <= place.paragraph->text.size() &&
           !insideSurrogatePair(place.paragraph->text, position.offset);
}

Result<void> checkSelection(const Document& document, const Selection& selection) {
    const auto [anchor, head] = placesOf(document, selection);
    if (fits(anchor, selection.anchor) && fits(head, selection.head) && anchor.story == head.story)
        return {};
    return Error{ErrorCode::InvalidArgument, "the selection is not at places in paragraphs of one story",
                 "selection"};
}

// The nearest valid position to one that was mapped. Changes `place` if the block is not there.
Position repaired(const Document& document, Position position, Place& place) {
    if (!place.paragraph) {
        const Position start = bodyStart(document);
        place = placeOf(document, start.block);
        return start;
    }
    position.offset = std::min(position.offset, static_cast<std::uint32_t>(place.paragraph->text.size()));
    if (insideSurrogatePair(place.paragraph->text, position.offset))
        --position.offset;
    return position;
}

// The same for a selection, which stays in one story: else it collapses to its head (SPEC 5.3).
Selection repaired(const Document& document, const Selection& mapped) {
    auto [anchor, head] = placesOf(document, mapped);
    Selection result{repaired(document, mapped.anchor, anchor), repaired(document, mapped.head, head)};
    if (anchor.story != head.story)
        result.anchor = result.head;
    return result;
}

// --- Transactions

struct Outcome {
    Document document;
    std::vector<Applied> applied;
    Mapping mapping;
};

Result<Outcome> perform(const Document& before, const Transaction& transaction) {
    Outcome outcome{before, {}, {}};
    outcome.applied.reserve(transaction.steps.size());
    for (const Step& step : transaction.steps) {
        Result<Applied> applied = applyStep(outcome.document, step);
        if (!applied)
            return applied.error();
        outcome.mapping.append(applied.value().mapping);
        outcome.applied.push_back(std::move(applied).value());
    }
    if (!transaction.steps.empty()) {
#ifdef NDEBUG
        const std::vector<Violation> violations = validateTouched(before, outcome.document);
#else
        const std::vector<Violation> violations = validate(outcome.document);
#endif
        if (!violations.empty())
            return Error{ErrorCode::InvalidArgument, violations.front().message,
                         "block " + std::to_string(violations.front().block.value)};
    }
    if (transaction.selectionAfter)
        if (const auto checked = checkSelection(outcome.document, *transaction.selectionAfter); !checked)
            return checked.error();
    return outcome;
}

// Turns what the action throws into an Error. The messages are short enough to need no memory.
template <class Action> auto guarded(const Action& action) -> decltype(action()) {
    try {
        return action();
    } catch (const std::bad_alloc&) {
        return Error{ErrorCode::OutOfMemory, "out of memory", {}};
    } catch (...) {
        return Error{ErrorCode::InvalidArgument, "edit failed", {}};
    }
}

// Room for `count` more, growing geometrically, so that adding them cannot fail.
template <class T> void reserveMore(std::vector<T>& items, std::size_t count) {
    if (items.capacity() - items.size() < count)
        items.reserve(std::max(items.size() + count, 2 * items.capacity()));
}

// `last`, a pure insertion, with the text that `next` inserted right behind it: one step to undo, however
// many keys it took. Both are of the same attributes and in one paragraph.
// shortcut: copies `last`, so that a failure changes nothing; typing without a space grows it key by key.
// Start a new one above some length if that ever shows in a measurement.
Applied joined(const Applied& last, const Applied& next) {
    Applied result = last;
    auto& step = std::get<ReplaceText>(result.step);
    const InlineSlice& more = std::get<ReplaceText>(next.step).slice;
    // A step holds its text as given. Each key is made legal on its own, as it was when it was typed:
    // else two halves of a surrogate pair would become the pair on redo.
    const std::u16string text = legalContent(more.text);
    step.slice.text = legalContent(step.slice.text) + text;
    step.slice.objects.insert(step.slice.objects.end(), more.objects.begin(), more.objects.end());
    const auto length = static_cast<std::uint32_t>(text.size());
    appendRuns(step.slice.runs, more.runs); // they may differ in the minute of a tracked insertion
    std::get<ReplaceText>(result.inverse).to += length;
    result.mapping.append(next.mapping); // key by key, so that `deleted` stays what it was
    // An anchor was as before the first key that changed it, and is as after the last.
    for (const AnchorPatch& patch : next.anchors) {
        const auto at = std::ranges::lower_bound(result.anchors, patch.id, {}, &AnchorPatch::id);
        if (at != result.anchors.end() && at->id == patch.id)
            at->after = patch.after;
        else
            result.anchors.insert(at, patch);
    }
    return result;
}

// Whitespace that ends a word; no-break spaces do not.
bool isSpace(char16_t unit) {
    return unit == u' ' || unit == u'\t' || unit == u'\n' || unit == 0x3000 ||
           (unit >= 0x2000 && unit <= 0x200A && unit != 0x2007);
}

// Whether the runs have the same attributes, but for the time at which one author inserted them.
bool isTypedLike(Run a, const Run& b) {
    const auto insertedBy = [](const Ref<RevisionMarks>& marks) -> const std::u16string* {
        const bool isPlain = marks && marks->inserted && !marks->deleted && !marks->formatted;
        return isPlain && !marks->inserted->move ? &marks->inserted->info->author : nullptr;
    };
    const std::u16string* one = insertedBy(a.marks);
    const std::u16string* other = insertedBy(b.marks);
    if (one && other && *one == *other)
        a.marks = b.marks;
    return sameAttributes(a, b);
}

constexpr std::chrono::seconds typingPause{1};

} // namespace

Editor::Editor(Document initial, Clock clock, WallClock wallClock)
    : document_(std::move(initial)), clock_(std::move(clock)), wallClock_(std::move(wallClock)) {
    const Position start = bodyStart(document_);
    selection_ = {start, start};
    skipUsed(ids_, document_);
}

Result<void> Editor::setSelection(Selection selection) {
    return guarded([&]() -> Result<void> {
        if (const auto checked = checkSelection(document_, selection); !checked)
            return checked;
        if (selection != selection_) {
            selection_ = selection;
            lastKeystroke_.reset();
            typingProps_.reset();
        }
        return {};
    });
}

std::optional<Editor::Keystroke> Editor::keystrokeOf(const std::vector<Step>& steps,
                                                     std::chrono::steady_clock::time_point at) {
    const auto* text = std::get_if<ReplaceText>(&steps.back());
    if (!text || text->slice.text.empty())
        return {};
    const auto length = static_cast<std::uint32_t>(text->slice.text.size());
    return Keystroke{text->block, text->from + length, text->slice.runs.back(),
                     isSpace(text->slice.text.back()), at};
}

bool Editor::continuesTyping(const std::vector<Step>& steps,
                             std::chrono::steady_clock::time_point now) const {
    if (!lastKeystroke_ || steps.size() != 1)
        return false;
    const Keystroke& last = *lastKeystroke_;
    const auto* text = std::get_if<ReplaceText>(&steps.front());
    return text && text->from == text->to && !text->slice.text.empty() && text->block == last.block &&
           text->from == last.end && now - last.at < typingPause &&
           (!last.endsInSpace || isSpace(text->slice.text.front())) &&
           std::ranges::all_of(
               text->slice.runs, [&last](const Run& run) { return isTypedLike(run, last.attributes); });
}

Result<void> Editor::run(const Transaction& transaction) {
    return guarded([&]() -> Result<void> {
        if (isNotifying_)
            return Error{ErrorCode::InvalidArgument, "no edits while observers are told", "Editor::run"};
        if (transaction.steps.empty()) {
            const Result<void> moved =
                transaction.selectionAfter ? setSelection(*transaction.selectionAfter) : Result<void>();
            if (moved && transaction.typingProps)
                typingProps_ = transaction.typingProps;
            return moved;
        }
        Result<Outcome> performed = perform(document_, transaction);
        if (!performed)
            return performed.error();
        Outcome& outcome = performed.value();

        const Selection after =
            transaction.selectionAfter
                ? *transaction.selectionAfter
                : repaired(outcome.document, {outcome.mapping.map(selection_.anchor, Gravity::After).pos,
                                              outcome.mapping.map(selection_.head, Gravity::After).pos});

        std::optional<Keystroke> keystroke;
        bool merges = false;
        if (transaction.coalesce == CoalesceKey::Typing) {
            const auto now = clock_();
            merges = continuesTyping(transaction.steps, now);
            keystroke = keystrokeOf(transaction.steps, now);
        }

        // Everything that can fail comes before the first change to the editor.
        Change change{document_, std::move(outcome.document), std::move(outcome.mapping)};
        const StateId state{lastState_.value + 1};
        const bool isJoined = transaction.joins == state_ && state_ != saved_ && state_ != snapshot_ &&
                              !done_.empty() && done_.back().stateAfter == state_;
        if (isJoined) {
            Entry& entry = done_.back();
            reserveMore(entry.applied, outcome.applied.size());
            for (Applied& each : outcome.applied)
                entry.applied.push_back(std::move(each));
            entry.after = after;
            entry.stateAfter = state;
        } else if (merges) {
            Entry& entry = done_.back();
            Applied& next = outcome.applied.front(); // typing that merges is one step
            Applied& last = entry.applied.back();
            const auto& typed = std::get<ReplaceText>(last.step);
            if (typed.from == typed.to) {
                last = joined(last, next); // built before it is moved in
            } else {                       // typed over a selection: that stays as it is
                reserveMore(entry.applied, 1);
                entry.applied.push_back(std::move(next));
            }
            entry.after = after;
            entry.stateAfter = state;
        } else {
            reserveMore(done_, 1);
            done_.push_back(
                {std::move(outcome.applied), selection_, after, state_, state, transaction.label});
        }
        undone_.clear();
        document_ = change.after;
        if (after != selection_ || transaction.typingProps)
            typingProps_ = transaction.typingProps;
        selection_ = after;
        state_ = lastState_ = state;
        lastKeystroke_ = std::move(keystroke);
        notify(change);
        return {};
    });
}

bool Editor::travel(bool isUndo) {
    std::vector<Entry>& from = isUndo ? done_ : undone_;
    std::vector<Entry>& to = isUndo ? undone_ : done_;
    if (isNotifying_ || from.empty())
        return false;
    try {
        Entry& entry = from.back();
        Document changed = document_;
        Mapping mapping;
        const std::size_t count = entry.applied.size();
        for (std::size_t i = 0; i < count; ++i) {
            const Applied& applied = entry.applied[isUndo ? count - 1 - i : i];
            if (!(isUndo ? undoStep(changed, applied) : redoStep(changed, applied)))
                return false;
            mapping.append(isUndo ? applied.mapping.inverted() : applied.mapping);
        }
        const Change change{document_, std::move(changed), std::move(mapping)};
        reserveMore(to, 1);

        // Nothing below can fail.
        selection_ = isUndo ? entry.before : entry.after;
        state_ = isUndo ? entry.stateBefore : entry.stateAfter;
        to.push_back(std::move(entry));
        from.pop_back();
        document_ = change.after;
        lastKeystroke_.reset();
        typingProps_.reset();
        notify(change);
        return true;
    } catch (...) {
        return false;
    }
}

bool Editor::undo() { return travel(true); }

bool Editor::redo() { return travel(false); }

std::optional<UndoLabel> Editor::undoLabel() const {
    return done_.empty() ? std::nullopt : std::optional(done_.back().label);
}

std::optional<UndoLabel> Editor::redoLabel() const {
    return undone_.empty() ? std::nullopt : std::optional(undone_.back().label);
}

SaveSnapshot Editor::takeSaveSnapshot() {
    lastKeystroke_.reset();
    snapshot_ = state_;
    return {document_, state_};
}

Subscription Editor::onChange(std::function<void(const Change&)> callback) {
    auto shared = std::make_shared<const Subscription::Callback>(std::move(callback));
    if (!isNotifying_) // notify() goes through the list by index
        std::erase_if(observers_, [](const auto& observer) { return observer.expired(); });
    observers_.emplace_back(shared);
    return Subscription(std::move(shared));
}

void Editor::notify(const Change& change) {
    isNotifying_ = true;
    const std::size_t count = observers_.size(); // not those that register now
    for (std::size_t i = 0; i < count; ++i) {
        // Holding it keeps a callback alive that destroys its own subscription.
        if (const auto callback = observers_[i].lock()) {
            try {
                (*callback)(change);
            } catch (...) { // NOLINT(bugprone-empty-catch): the change is made; the others must hear of it
            }
        }
    }
    isNotifying_ = false;
}

void Editor::setAuthor(std::u16string_view author) { author_ = legalText(author); }

Result<Document> applyToCopy(const Document& document, const Transaction& transaction) {
    return guarded([&]() -> Result<Document> {
        Result<Outcome> performed = perform(document, transaction);
        if (!performed)
            return performed.error();
        return std::move(performed.value().document);
    });
}

} // namespace de
