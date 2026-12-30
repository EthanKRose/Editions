#include "core/commands/draft.h"
#include "core/model/walk.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

// Anchors around blocks that went to another cell (SPEC 6.1).

namespace de {

namespace {

// The paragraphs of a document in reading order.
struct Paragraphs {
    explicit Paragraphs(const Document& document) {
        for (const Ref<Story>& story : document.stories->all())
            walk(story->blocks, [this](BlockId id, const Paragraph* paragraph) {
                if (!paragraph)
                    return;
                order.emplace(id, all.size());
                all.push_back(paragraph);
            });
    }

    std::vector<const Paragraph*> all; // held by the document
    std::unordered_map<BlockId, std::size_t> order;
};

// The anchors of `now` that are not as moveAnchors() makes them, as they should be.
std::vector<AnchorRecord> anchorsOverMoved(const Document& before, const Document& now,
                                           const std::unordered_map<BlockId, Position>& dropped) {
    std::vector<AnchorRecord> result;
    std::vector<std::size_t> wide; // the anchors that can be wrong
    for (std::size_t i = 0; i < before.anchors->size(); ++i) {
        const Anchor& each = before.anchors->anchors()[i];
        if (each.start.block != each.end.block || dropped.contains(each.start.block))
            wide.push_back(i);
    }
    if (wide.empty())
        return result;

    const Paragraphs old(before);
    const Paragraphs left(now);
    // For each old paragraph the last one up to it that is left, by its old number.
    std::vector<std::optional<std::size_t>> lastLeft;
    lastLeft.reserve(old.all.size());
    for (std::size_t i = 0; i < old.all.size(); ++i)
        lastLeft.push_back(left.order.contains(old.all[i]->id) ? std::optional(i)
                           : i > 0                             ? lastLeft.back()
                                                               : std::nullopt);
    const auto nowAt = [&](std::size_t index) { return left.order.at(old.all[index]->id); };

    for (const std::size_t index : wide) {
        const AnchorRecord was = before.anchors->at(index);
        const std::optional<AnchorRecord> kept = now.anchors->find(was.anchor.id);
        const auto isDropped = [&dropped](Position end) { return dropped.contains(end.block); };
        const auto isThere = [&](Position end) { return isDropped(end) || left.order.contains(end.block); };
        const bool isMoving = isDropped(was.anchor.start) || isDropped(was.anchor.end);
        if (!kept && !(isMoving && isThere(was.anchor.start) && isThere(was.anchor.end)))
            continue;
        AnchorRecord wanted = kept.value_or(was);
        if (isMoving) {
            // Of the other end the place is known, but the two can have been swapped.
            const Anchor known = wanted.anchor;
            const auto placeOf = [&](Position end, Position same, Position other) {
                const bool isSwapped = same.block != end.block && other.block == end.block;
                return isDropped(end) ? dropped.at(end.block) : isSwapped ? other : same;
            };
            wanted.anchor.start = placeOf(was.anchor.start, known.start, known.end);
            wanted.anchor.end = placeOf(was.anchor.end, known.end, known.start);
        }
        const std::size_t first = old.order.at(was.anchor.start.block);
        const std::size_t last = old.order.at(was.anchor.end.block);
        // Where the ends are in the new order, or what is left before them.
        const auto numberOf = [&](Position end, std::size_t number) {
            if (isDropped(end))
                return std::optional(left.order.at(dropped.at(end.block).block));
            return lastLeft[number] ? std::optional(nowAt(*lastLeft[number])) : std::nullopt;
        };
        const auto start = numberOf(was.anchor.start, first), end = numberOf(was.anchor.end, last);
        if ((start && end && *start > *end) ||
            left.order.at(wanted.anchor.start.block) > left.order.at(wanted.anchor.end.block)) {
            std::optional<std::size_t> lowest, highest;
            for (std::size_t i = first; i <= last; ++i) {
                if (lastLeft[i] != i)
                    continue;
                lowest = std::min(lowest.value_or(nowAt(i)), nowAt(i));
                highest = std::max(highest.value_or(nowAt(i)), nowAt(i));
            }
            if (lowest && highest) {
                const Paragraph& final = *left.all[*highest];
                wanted.anchor.start = {left.all[*lowest]->id, 0};
                wanted.anchor.end = {final.id, static_cast<std::uint32_t>(final.text.size())};
            } else {
                std::swap(wanted.anchor.start, wanted.anchor.end);
            }
        }
        if (wanted != kept)
            result.push_back(std::move(wanted));
    }
    return result;
}

} // namespace

void moveAnchors(Draft& draft, const Document& before, const std::unordered_map<BlockId, Position>& dropped) {
    for (AnchorRecord& each : anchorsOverMoved(before, draft.document(), dropped)) {
        const AnchorId id = each.anchor.id;
        draft.add(SetAnchor{id, std::move(each)});
    }
}

Ref<AnchorTable> withMovedAnchors(const Document& before, const Document& now) {
    const std::vector<AnchorRecord> moved = anchorsOverMoved(before, now, {});
    if (moved.empty())
        return now.anchors;
    std::vector<AnchorRecord> records;
    records.reserve(now.anchors->size());
    for (std::size_t i = 0; i < now.anchors->size(); ++i) {
        const AnchorId id = now.anchors->anchors()[i].id;
        const auto same =
            std::ranges::find_if(moved, [id](const AnchorRecord& each) { return each.anchor.id == id; });
        records.push_back(same == moved.end() ? now.anchors->at(i) : *same);
    }
    return std::make_shared<const AnchorTable>(std::move(records));
}

} // namespace de
