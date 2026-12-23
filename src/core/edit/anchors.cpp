#include "core/edit/block_path.h"
#include "core/edit/mapping.h"
#include "core/edit/step.h"
#include "core/model/walk.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <string>
#include <unordered_map>
#include <utility>
#include <variant>
#include <vector>

// What each step does to the anchors (SPEC 5.4 and 6.1).

namespace de {

namespace {

Error invalid(AnchorId anchor, std::string message) {
    return {ErrorCode::InvalidArgument, std::move(message), "anchor " + std::to_string(anchor.value)};
}

// --- Where blocks are

struct Place {
    std::size_t story = 0, order = 0;     // order: in reading order
    const Paragraph* paragraph = nullptr; // nullptr: another kind of block, or not found
};
using Places = std::unordered_map<BlockId, Place>; // of the blocks that somebody asks for

// Fills in the places. Walks the whole document once, whatever their number.
void locate(const Document& document, Places& places) {
    if (places.empty())
        return;
    std::size_t order = 0;
    std::size_t number = 0;
    for (const Ref<Story>& story : document.stories->all()) {
        ++number;
        walk(story->blocks, [&](BlockId id, const Paragraph* paragraph) {
            ++order;
            if (const auto found = places.find(id); found != places.end())
                found->second = {number, order, paragraph};
        });
    }
}

// Whether the positions, both in one story, are in the wrong order.
bool isReversed(const Places& places, Position start, Position end) {
    if (start.block == end.block)
        return start.offset > end.offset;
    return places.at(start.block).order > places.at(end.block).order;
}

// --- The table

// The table with the state before or after a step for each anchor that it changed.
Ref<AnchorTable> patched(const AnchorTable& table, const std::vector<AnchorPatch>& patches,
                         std::optional<AnchorRecord> AnchorPatch::* side) {
    std::vector<Anchor> moved(table.anchors().begin(), table.anchors().end());
    const bool onlyMoved = std::ranges::all_of(patches, [&](const AnchorPatch& patch) {
        const std::optional<AnchorRecord>& record = patch.*side;
        const auto found = std::ranges::lower_bound(moved, patch.id, {}, &Anchor::id);
        if (!record || found == moved.end() || found->id != patch.id ||
            table.at(static_cast<std::size_t>(found - moved.begin())).payload != record->payload)
            return false;
        *found = record->anchor;
        return true;
    });
    if (onlyMoved)
        return std::make_shared<const AnchorTable>(table, std::move(moved));

    std::vector<AnchorRecord> records;
    records.reserve(table.size() + patches.size());
    for (std::size_t i = 0; i < table.size(); ++i)
        if (!std::ranges::binary_search(patches, table.anchors()[i].id, {}, &AnchorPatch::id))
            records.push_back(table.at(i));
    for (const AnchorPatch& patch : patches)
        if (const std::optional<AnchorRecord>& record = patch.*side)
            records.push_back(*record);
    return std::make_shared<const AnchorTable>(std::move(records));
}

// --- Mapping

// The blocks in which a position may move or lose its place, sorted by ID.
std::vector<BlockId> touchedBy(const Applied& applied) {
    if (const auto* text = std::get_if<ReplaceText>(&applied.step))
        return {text->block};
    if (const auto* split = std::get_if<SplitParagraph>(&applied.step))
        return {split->block};
    if (const auto* join = std::get_if<JoinParagraphs>(&applied.step))
        return {join->second};
    std::vector<BlockId> result;
    const auto add = [&result](BlockId id, const Paragraph* paragraph) {
        if (paragraph)
            result.push_back(id);
    };
    if (const auto* old = std::get_if<ReplaceChildren>(&applied.inverse))
        walkChildren(old->newChildren, add);
    else if (const auto* part = std::get_if<SetPart>(&applied.inverse))
        if (const auto* story = std::get_if<SetStory>(&part->value))
            walk(story->story->blocks, add);
    std::ranges::sort(result);
    return result;
}

// An anchor with an end in a touched block.
struct Candidate {
    std::size_t index = 0; // in the table
    Anchor old, now;
    bool isRemoved = false; // then `now` means nothing
};

// The ends where the mapping sends them. Both ends of an InlineWrapper are in one paragraph, and no step
// sends positions of one paragraph into two, except a split, which must not be inside. So one never comes to
// span paragraphs.
Anchor mapped(const Applied& applied, const Anchor& old) {
    // The start of a wrapper takes in what is inserted at it, but goes along when its paragraph is split.
    const bool takesIn =
        old.kind == AnchorKind::InlineWrapper && !std::holds_alternative<SplitParagraph>(applied.step);
    const bool isEmpty = old.start == old.end;
    Anchor now = old;
    now.start = applied.mapping.map(old.start, takesIn || isEmpty ? Gravity::Before : Gravity::After).pos;
    now.end = applied.mapping.map(old.end, takesIn && !isEmpty ? Gravity::After : Gravity::Before).pos;
    return now;
}

// After blocks were replaced: moves ends out of surrogate pairs of new texts, and swaps reversed ends.
void repairEnds(const Document& after, const std::vector<BlockId>& touched,
                std::vector<Candidate>& candidates) {
    Places places;
    for (const Candidate& each : candidates) {
        if (each.isRemoved)
            continue;
        const auto& [id, kind, start, end] = each.now;
        if (start.block != end.block)
            places.insert({{start.block, {}}, {end.block, {}}});
        else if (std::ranges::binary_search(touched, start.block)) // still there, perhaps with another text
            places.insert({start.block, {}});
    }
    locate(after, places);
    for (Candidate& each : candidates) {
        if (each.isRemoved)
            continue;
        for (Position* end : {&each.now.start, &each.now.end}) {
            const auto found = places.find(end->block);
            if (found != places.end() && insideSurrogatePair(found->second.paragraph->text, end->offset))
                --end->offset;
        }
        if (isReversed(places, each.now.start, each.now.end))
            std::swap(each.now.start, each.now.end);
    }
}

// What each kind does when nothing is left of all that it covered.
void loseRange(const ReplaceText* text, Candidate& anchor) {
    switch (anchor.old.kind) {
    case AnchorKind::Bookmark:
    case AnchorKind::CommentRange:
        anchor.isRemoved = true;
        return;
    case AnchorKind::InlineWrapper: // stays around new text if that replaces exactly its range
        if (!text || text->slice.text.empty() || text->from != anchor.old.start.offset ||
            text->to != anchor.old.end.offset)
            anchor.isRemoved = true;
        return;
    case AnchorKind::OpaqueRange: // stays before any new text
        if (text)
            anchor.now.start = anchor.now.end = {text->block, text->from};
        return;
    }
}

// If a wrapper has taken in the end of the new text, the ones that came after it start after that. Without
// this both would take in text that is inserted between them.
void keepApart(const ReplaceText& text, std::vector<Candidate>& candidates) {
    const std::uint32_t newEnd = text.from + static_cast<std::uint32_t>(text.slice.text.size());
    std::uint32_t firstEnd = std::numeric_limits<std::uint32_t>::max();
    for (const auto& [index, old, now, isRemoved] : candidates)
        if (!isRemoved && old.kind == AnchorKind::InlineWrapper && now.end.offset >= newEnd)
            firstEnd = std::min(firstEnd, old.end.offset);
    for (auto& [index, old, now, isRemoved] : candidates) {
        if (!isRemoved && old.kind == AnchorKind::InlineWrapper && old.start.offset >= firstEnd) {
            now.start.offset = std::max(now.start.offset, newEnd);
            now.end.offset = std::max(now.end.offset, newEnd);
        }
    }
}

// What the step did to the anchors of the document before it, sorted by ID; `after` has the new tree. Fails
// for a split inside an InlineWrapper.
Result<std::vector<AnchorPatch>> mapAnchors(const AnchorTable& table, const Document& after,
                                            const Applied& applied) {
    if (table.size() == 0)
        return std::vector<AnchorPatch>();
    const std::vector<BlockId> touched = touchedBy(applied);
    if (touched.empty())
        return std::vector<AnchorPatch>();
    const auto isTouched = [&touched](Position position) {
        return std::ranges::binary_search(touched, position.block);
    };
    const auto* split = std::get_if<SplitParagraph>(&applied.step);
    std::vector<Candidate> candidates;
    for (std::size_t i = 0; i < table.size(); ++i) {
        const Anchor& old = table.anchors()[i];
        if (!isTouched(old.start) && !isTouched(old.end))
            continue;
        if (split && old.kind == AnchorKind::InlineWrapper && old.start.offset < split->offset &&
            split->offset < old.end.offset)
            return invalid(old.id, "a content control in a line of text cannot be split");
        const Anchor now = mapped(applied, old);
        const bool isStoryGone = now.start.block == BlockId{} || now.end.block == BlockId{};
        candidates.push_back({i, old, now, isStoryGone});
    }

    const auto* text = std::get_if<ReplaceText>(&applied.step);
    const bool isRebuilt = std::holds_alternative<ReplaceChildren>(applied.step) ||
                           std::holds_alternative<SetPart>(applied.step);
    if (isRebuilt)
        repairEnds(after, touched, candidates);
    for (Candidate& each : candidates) {
        const auto& [id, kind, start, end] = each.old;
        if (each.isRemoved || start == end)
            continue;
        const bool isReplaced =
            text && start.block == end.block && text->from <= start.offset && end.offset <= text->to;
        if (isReplaced || each.now.start == each.now.end)
            loseRange(text, each);
    }
    if (text)
        keepApart(*text, candidates);

    std::vector<AnchorPatch> patches;
    for (const auto& [index, old, now, isRemoved] : candidates) {
        if (!isRemoved && now == old)
            continue;
        const AnchorRecord before = table.at(index);
        AnchorPatch& patch = patches.emplace_back(AnchorPatch{old.id, before, {}});
        if (!isRemoved)
            patch.after = AnchorRecord{now, before.payload};
    }
    return patches;
}

// Whether each anchor can be as it is after its patch. Walks the document once.
Result<void> check(const Document& document, const std::vector<AnchorPatch>& patches) {
    Places places;
    for (const auto& [id, before, after] : patches)
        if (after)
            places.insert({{after->anchor.start.block, {}}, {after->anchor.end.block, {}}});
    locate(document, places);
    for (const auto& [id, before, after] : patches) {
        if (!after)
            continue;
        const auto& [anchor, payload] = *after;
        if (id == AnchorId{} || anchor.id != id || !payload)
            return invalid(id, "the record has no ID, another one, or no payload");
        for (const Position& end : {anchor.start, anchor.end}) {
            const Paragraph* paragraph = places.at(end.block).paragraph;
            if (!paragraph || end.offset > paragraph->text.size() ||
                insideSurrogatePair(paragraph->text, end.offset))
                return invalid(id, "an end is not a place in a paragraph");
        }
        if (places.at(anchor.start.block).story != places.at(anchor.end.block).story ||
            isReversed(places, anchor.start, anchor.end))
            return invalid(id, "the ends are in two stories or in the wrong order");
        if (anchor.kind == AnchorKind::InlineWrapper && anchor.start.block != anchor.end.block)
            return invalid(id, "a content control in a line of text cannot span paragraphs");
    }
    return {};
}

// What differs between two tables, sorted by ID.
std::vector<AnchorPatch> difference(const AnchorTable& before, const AnchorTable& after) {
    std::vector<AnchorPatch> result;
    for (std::size_t i = 0, j = 0; i < before.size() || j < after.size();) {
        const bool isOld =
            i < before.size() && (j == after.size() || before.anchors()[i].id <= after.anchors()[j].id);
        const bool isNew =
            j < after.size() && (i == before.size() || after.anchors()[j].id <= before.anchors()[i].id);
        const bool isSame = isOld && isNew && before.anchors()[i] == after.anchors()[j] &&
                            (before.payload(i) == after.payload(j) || before.at(i) == after.at(j));
        if (!isSame) {
            AnchorPatch& patch = result.emplace_back();
            if (isOld)
                patch.before = before.at(i);
            if (isNew)
                patch.after = after.at(j);
            patch.id = isOld ? before.anchors()[i].id : after.anchors()[j].id;
        }
        i += isOld ? 1U : 0U;
        j += isNew ? 1U : 0U;
    }
    return result;
}

// The tree change of a step alone, then the recorded state of the anchors. For undo and redo.
Result<void> replay(Document& working, const Step& step, const std::vector<AnchorPatch>& patches,
                    std::optional<AnchorRecord> AnchorPatch::* side) {
    Document changed = working;
    if (!std::holds_alternative<SetAnchor>(step))
        if (const auto done = applyToTree(changed, step); !done)
            return done.error();
    if (!patches.empty())
        changed.anchors = patched(*changed.anchors, patches, side);
    // Nothing may touch `working` before this move, so that running out of memory leaves it unchanged.
    working = std::move(changed);
    return {};
}

} // namespace

Result<Applied> apply(Document& working, const SetAnchor& step) {
    if (step.id == AnchorId{})
        return invalid(step.id, "the anchor has no ID");
    std::optional<AnchorRecord> old = working.anchors->find(step.id);
    if (!step.record && !old)
        return invalid(step.id, "there is no such anchor");
    std::vector<AnchorPatch> patches{{step.id, old, step.record}};
    if (const auto checked = check(working, patches); !checked)
        return checked.error();
    Applied applied{step, SetAnchor{step.id, old}, {}};
    if (old != step.record) {
        applied.anchors = std::move(patches);
        working.anchors = patched(*working.anchors, applied.anchors, &AnchorPatch::after);
    }
    return applied;
}

Result<Applied> applyAnchors(Document& working, const Ref<AnchorTable>& table) {
    if (!table)
        return invalid(AnchorId{}, "there is no table");
    const auto isSame = [](const Anchor& a, const Anchor& b) { return a.id == b.id; };
    if (std::ranges::adjacent_find(table->anchors(), isSame) != table->anchors().end())
        return invalid(AnchorId{}, "two anchors have the same ID");
    Applied applied{SetPart{table}, SetPart{working.anchors}, {}, difference(*working.anchors, *table)};
    if (const auto checked = check(working, applied.anchors); !checked)
        return checked.error();
    working.anchors = table;
    return applied;
}

Result<Applied> applyStep(Document& working, const Step& step) {
    Document changed = working; // takes the place of `working` only when everything has worked
    Result<Applied> result = applyToTree(changed, step);
    if (!result)
        return result;
    Applied& applied = result.value();
    Result<std::vector<AnchorPatch>> patches = mapAnchors(*working.anchors, changed, applied);
    if (!patches)
        return patches.error();
    if (!patches.value().empty()) {
        applied.anchors = std::move(patches).value();
        changed.anchors = patched(*working.anchors, applied.anchors, &AnchorPatch::after);
    }
    working = std::move(changed);
    return result;
}

Result<void> undoStep(Document& working, const Applied& applied) {
    return replay(working, applied.inverse, applied.anchors, &AnchorPatch::before);
}

Result<void> redoStep(Document& working, const Applied& applied) {
    return replay(working, applied.step, applied.anchors, &AnchorPatch::after);
}

} // namespace de
