#include "core/model/validate.h"

#include "core/model/node_checker.h"
#include "core/model/walk.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <map>
#include <span>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <unordered_set>
#include <variant>
#include <vector>

// Everything here that takes a block recurses with the nesting of blocks, which importers and commands cap
// (SPEC 5.5, 8.6).

namespace de {

namespace {

// Where a section may end (rule 3), for the blocks of one list.
enum class SectionEnds : std::uint8_t { Nowhere, Anywhere, LastParagraph };

SectionEnds inStory(const Story& story) {
    return story.kind == StoryKind::Body ? SectionEnds::Anywhere : SectionEnds::Nowhere;
}

// The same for one block of the list. A Wrapper passes it on to its children.
SectionEnds inBlock(SectionEnds list, bool isLast) {
    return list == SectionEnds::LastParagraph && !isLast ? SectionEnds::Nowhere : list;
}

SectionEnds inFieldBlock(SectionEnds block) {
    return block == SectionEnds::Nowhere ? SectionEnds::Nowhere : SectionEnds::LastParagraph;
}

using BlockIds = std::unordered_set<BlockId>;

struct FieldMarker {
    PairId pair;
    MarkerRole role;

    friend bool operator==(const FieldMarker&, const FieldMarker&) = default;
};

// Adds the markers among the objects, those in cached field results included.
void collectMarkers(const std::vector<InlineObject>& objects, std::vector<FieldMarker>& markers) {
    for (const InlineObject& object : objects) {
        if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object)) {
            if (*opaque && ((*opaque)->role != MarkerRole::None || (*opaque)->pair != PairId{}))
                markers.push_back({(*opaque)->pair, (*opaque)->role});
        } else if (const auto* field = std::get_if<Ref<Field>>(&object); field && *field) {
            collectMarkers((*field)->cached.objects, markers);
        }
    }
}

std::vector<FieldMarker> markersOf(const Paragraph& paragraph) {
    std::vector<FieldMarker> markers;
    collectMarkers(paragraph.objects, markers);
    return markers;
}

class Validator {
public:
    explicit Validator(const Document& document) : document_(document), checker_(document) {}

    std::vector<Violation> checkAll();
    std::vector<Violation> checkSince(const Document& before);

private:
    void checkBlocks(const BlockList& blocks, SectionEnds ends);
    void checkBlock(const Block& block, SectionEnds ends);
    void checkRow(const Ref<Row>& row);
    void checkCell(const Ref<Cell>& cell);

    // The same for what `after` does not share with `before`, an earlier version of the same node.
    // Whether a story went, or is of another kind now, which is the same to those that refer to it.
    bool compareStories(const StoryMap& before, const StoryMap& after);
    void compareStory(const Story& before, const Story& after);
    void compareBlocks(const BlockList& before, SectionEnds endsBefore, const BlockList& after,
                       SectionEnds ends);
    void compareBlock(const Block& before, SectionEnds endsBefore, const Block& after, SectionEnds ends);
    void compareRows(const Row& before, const Row& after);
    template <class Node, class Compare, class Check>
    void compareNodes(const std::vector<Ref<Node>>& before, const std::vector<Ref<Node>>& after,
                      Compare compare, Check check);
    void leave(const BlockList& blocks);
    void leave(const Block& block);
    void leave(const Ref<Row>& row);
    void leave(const Ref<Cell>& cell);

    void checkIdsAndAnchors(const BlockIds* only, const std::vector<AnchorRecord>& anchors);
    void checkCrossings(const BlockIds* only);
    void checkMarkers();

    const Document& document_;
    NodeChecker checker_;
    BlockIds new_;     // blocks, rows and cells that appeared
    BlockIds changed_; // paragraphs that changed, and everything that left its place
    // A paragraph with field markers came, went, or has other markers now, so their groups need a check.
    bool markersMoved_ = false;
    bool noteRemoved_ = false; // so all paragraphs have to be asked whether they refer to it
};

// --- Everything

std::vector<Violation> Validator::checkAll() {
    checker_.checkStoryMap();
    if (document_.stories) {
        for (const Ref<Story>& story : document_.stories->all()) {
            if (story) {
                checker_.check(*story);
                checkBlocks(story->blocks, inStory(*story));
            }
        }
    }
    checker_.checkStyles();
    checker_.checkNumbering();
    checker_.checkComments();
    checker_.checkSettings();
    checker_.checkFinalSection();
    checker_.checkAnchorTable();
    std::vector<AnchorRecord> anchors;
    if (document_.anchors)
        for (std::size_t i = 0; i < document_.anchors->size(); ++i)
            anchors.push_back(document_.anchors->at(i));
    checkIdsAndAnchors(nullptr, anchors);
    checkCrossings(nullptr);
    checkMarkers();
    return checker_.takeViolations();
}

void Validator::checkBlocks(const BlockList& blocks, SectionEnds ends) {
    const Block* last = blocks.empty() ? nullptr : &blocks.back();
    for (const Block& block : blocks)
        checkBlock(block, inBlock(ends, &block == last));
}

void Validator::checkBlock(const Block& block, SectionEnds ends) {
    std::visit(
        [&](const auto& node) {
            using Node = typename std::decay_t<decltype(node)>::element_type;
            if (!node) {
                checker_.report(0, {}, "a block is missing");
                return;
            }
            new_.insert(node->id);
            if constexpr (std::is_same_v<Node, const Paragraph>) {
                checker_.check(*node, ends != SectionEnds::Nowhere);
                markersMoved_ = markersMoved_ || !markersOf(*node).empty();
            } else {
                checker_.check(*node);
            }
            if constexpr (std::is_same_v<Node, const Table>) {
                for (const Ref<Row>& row : node->rows)
                    checkRow(row);
            } else if constexpr (std::is_same_v<Node, const FieldBlock>) {
                checkBlocks(node->children, inFieldBlock(ends));
            } else if constexpr (std::is_same_v<Node, const Wrapper>) {
                checkBlocks(node->children, ends);
            }
        },
        block);
}

void Validator::checkRow(const Ref<Row>& row) {
    if (!row)
        return; // reported with its table
    new_.insert(row->id);
    checker_.check(*row);
    for (const Ref<Cell>& cell : row->cells)
        checkCell(cell);
}

void Validator::checkCell(const Ref<Cell>& cell) {
    if (!cell)
        return; // reported with its table
    new_.insert(cell->id);
    checker_.check(*cell);
    checkBlocks(cell->children, SectionEnds::Nowhere);
}

// Rules 3 (unique IDs) and 4, which need the whole structure. With `only`, for those IDs only.
void Validator::checkIdsAndAnchors(const BlockIds* only, const std::vector<AnchorRecord>& anchors) {
    struct Place {
        std::size_t story, order;
        const Paragraph* paragraph; // nullptr: a block without text
    };
    std::unordered_map<BlockId, Place> places;
    if (document_.stories) {
        std::size_t story = 0;
        std::size_t order = 0;
        for (const Ref<Story>& each : document_.stories->all()) {
            ++story;
            if (!each)
                continue;
            walk(each->blocks, [&](BlockId id, const Paragraph* paragraph) {
                ++order;
                if (only && !only->contains(id))
                    return;
                if (id == BlockId{})
                    checker_.report(3, id, "a block has no ID");
                else if (!places.try_emplace(id, Place{story, order, paragraph}).second)
                    checker_.report(3, id, "two blocks have this ID");
            });
        }
    }

    const auto find = [&](Position position) -> const Place* {
        const auto found = places.find(position.block);
        if (found == places.end() || !found->second.paragraph)
            checker_.report(4, position.block, "an anchor points to a paragraph that does not exist");
        else if (position.offset > found->second.paragraph->text.size())
            checker_.report(4, position.block, "an anchor points past the end of the text");
        else if (insideSurrogatePair(found->second.paragraph->text, position.offset))
            checker_.report(4, position.block, "an anchor points into a surrogate pair");
        else
            return &found->second;
        return nullptr;
    };
    for (const AnchorRecord& record : anchors) {
        checker_.checkPayload(record);
        const Anchor& anchor = record.anchor;
        const Place* start = find(anchor.start);
        const Place* end = find(anchor.end);
        if (!start || !end)
            continue;
        if (start->story != end->story)
            checker_.report(4, anchor.start.block, "an anchor starts and ends in different stories");
        else if (start->order > end->order ||
                 (start->order == end->order && anchor.start.offset > anchor.end.offset))
            checker_.report(4, anchor.start.block, "an anchor starts after its end");
        else if (anchor.kind == AnchorKind::InlineWrapper && start->order != end->order)
            checker_.report(4, anchor.start.block, "an inline wrapper leaves its paragraph");
    }
}

// Rule 4: two InlineWrapper ranges in a paragraph are nested or apart. With `only`, in those paragraphs only.
void Validator::checkCrossings(const BlockIds* only) {
    struct Range {
        std::uint32_t start, end;
    };
    std::map<BlockId, std::vector<Range>> paragraphs; // sorted, so that reports come in a fixed order
    for (const Anchor& anchor :
         document_.anchors ? document_.anchors->anchors() : std::span<const Anchor>()) {
        const auto& [block, start] = anchor.start;
        if (anchor.kind == AnchorKind::InlineWrapper && anchor.end.block == block &&
            start <= anchor.end.offset && (!only || only->contains(block)))
            paragraphs[block].push_back({start, anchor.end.offset});
    }
    for (auto& [block, ranges] : paragraphs) {
        std::ranges::sort(ranges, [](const Range& a, const Range& b) { // the outer one first
            return a.start != b.start ? a.start < b.start : a.end > b.end;
        });
        std::vector<std::uint32_t> open; // ends of the ranges around the current one, the innermost last
        for (const Range& range : ranges) {
            while (!open.empty() && open.back() <= range.start)
                open.pop_back();
            if (!open.empty() && open.back() < range.end) {
                checker_.report(4, block, "two inline wrappers cross");
                break; // one report per paragraph
            }
            open.push_back(range.end);
        }
    }
}

// Each pair is begin, perhaps pieces of code and separate, and end, in this order and in one story
// (SPEC 4.6).
void Validator::checkMarkers() {
    struct Group {
        std::size_t story;
        MarkerRole last;
        BlockId block; // of the first marker
        bool inOrder;
    };
    std::map<PairId, Group> groups; // sorted, so that reports come in a fixed order
    if (document_.stories) {
        std::size_t story = 0;
        for (const Ref<Story>& each : document_.stories->all()) {
            ++story;
            if (!each)
                continue;
            walk(each->blocks, [&](BlockId id, const Paragraph* paragraph) {
                if (!paragraph)
                    return;
                for (const FieldMarker& marker : markersOf(*paragraph)) {
                    if (marker.pair == PairId{} || marker.role == MarkerRole::None) {
                        checker_.report(2, id, "a field marker has no pair, or a pair no field marker");
                        continue;
                    }
                    const auto found =
                        groups.try_emplace(marker.pair, Group{story, MarkerRole::None, id, true}).first;
                    Group& group = found->second;
                    group.inOrder =
                        group.inOrder && group.story == story && mayFollow(group.last, marker.role);
                    group.last = marker.role;
                }
            });
        }
    }
    for (const auto& [pair, group] : groups)
        if (!group.inOrder || group.last != MarkerRole::FieldEnd)
            checker_.report(2, group.block, "the markers of a field are incomplete or out of order");
}

// --- Only what changed

std::vector<Violation> Validator::checkSince(const Document& before) {
    const bool storiesChanged = before.stories != document_.stories;
    const bool storyRemoved =
        storiesChanged && compareStories(before.stories ? *before.stories : *emptyOf<StoryMap>(),
                                         document_.stories ? *document_.stories : *emptyOf<StoryMap>());
    const bool numberingChanged = before.numbering != document_.numbering;
    if (numberingChanged || !document_.numbering)
        checker_.checkNumbering();
    if (numberingChanged || before.styles != document_.styles || !document_.styles)
        checker_.checkStyles();
    const bool commentsChanged = before.comments != document_.comments;
    if (commentsChanged || storyRemoved || !document_.comments)
        checker_.checkComments();
    checker_.checkSettings();
    if (before.finalSection != document_.finalSection || storyRemoved || !document_.finalSection)
        checker_.checkFinalSection();
    if (!storiesChanged && !document_.stories)
        checker_.checkStoryMap();

    // Anchors that changed, that point into something that did, or whose comment may be gone.
    checker_.checkAnchorTable();
    std::vector<AnchorRecord> anchors;
    BlockIds wanted = new_;
    BlockIds controlled; // paragraphs in which an InlineWrapper may cross another one now
    const auto moved = [this](BlockId id) { return new_.contains(id) || changed_.contains(id); };
    const bool tableChanged = before.anchors != document_.anchors;
    const std::span<const Anchor> old =
        before.anchors ? before.anchors->anchors() : std::span<const Anchor>();
    std::size_t j = 0; // both tables are sorted by ID, so one walk finds the old version of each anchor
    for (std::size_t i = 0; document_.anchors && i < document_.anchors->size(); ++i) {
        const Anchor& anchor = document_.anchors->anchors()[i];
        bool check = moved(anchor.start.block) || moved(anchor.end.block) ||
                     (commentsChanged && anchor.kind == AnchorKind::CommentRange);
        if (!check && tableChanged) {
            while (j < old.size() && old[j].id < anchor.id)
                ++j;
            check = j == old.size() || old[j] != anchor;
            if (!check) {
                const Ref<AnchorPayload>& was = before.anchors->payload(j);
                const Ref<AnchorPayload>& is = document_.anchors->payload(i);
                check = was != is && !(was && is && *was == *is);
            }
        }
        if (check) {
            anchors.push_back(document_.anchors->at(i));
            wanted.insert({anchor.start.block, anchor.end.block});
            if (anchor.kind == AnchorKind::InlineWrapper)
                controlled.insert(anchor.start.block);
        }
    }
    if (!wanted.empty())
        checkIdsAndAnchors(&wanted, anchors);
    if (!controlled.empty())
        checkCrossings(&controlled);
    if (markersMoved_)
        checkMarkers();
    if (noteRemoved_ && document_.stories)
        for (const Ref<Story>& story : document_.stories->all())
            if (story)
                walk(story->blocks, [this, &moved](BlockId id, const Paragraph* paragraph) {
                    if (paragraph && !moved(id)) // or it has been checked
                        checker_.checkNotes(paragraph->objects, id);
                });
    return checker_.takeViolations();
}

bool Validator::compareStories(const StoryMap& before, const StoryMap& after) {
    if (after.differsOnlyInBody(before)) {
        compareStory(*before.body(), *after.body());
        return false;
    }
    checker_.checkStoryMap();
    bool isRemoved = false;
    auto old = before.begin(); // both are sorted by ID, so one walk finds the old version of each story
    const auto skip = [&] {
        if (*old) {
            isRemoved = true;
            noteRemoved_ = noteRemoved_ || (*old)->kind == StoryKind::Footnote;
            leave((*old)->blocks);
        }
        ++old;
    };
    for (const Ref<Story>& story : after) {
        if (!story)
            continue; // reported with the map
        while (old != before.end() && *old != story && (!*old || (*old)->id < story->id))
            skip();
        if (old != before.end() && *old == story) {
            ++old;
        } else if (old != before.end() && (*old)->id == story->id && (*old)->kind == story->kind) {
            compareStory(**old, *story);
            ++old;
        } else {
            checker_.check(*story);
            checkBlocks(story->blocks, inStory(*story));
            if (old != before.end() && (*old)->id == story->id)
                skip();
        }
    }
    while (old != before.end())
        skip();
    return isRemoved;
}

void Validator::compareStory(const Story& before, const Story& after) {
    checker_.check(after);
    compareBlocks(before.blocks, inStory(before), after.blocks, inStory(after));
}

void Validator::compareBlocks(const BlockList& before, SectionEnds endsBefore, const BlockList& after,
                              SectionEnds ends) {
    const Block* lastBefore = before.empty() ? nullptr : &before.back();
    const Block* last = after.empty() ? nullptr : &after.back();

    // Leave out the chunks that both lists share.
    std::unordered_set<const void*> oldChunks;
    for (const Ref<BlockList::Chunk>& chunk : before.chunks())
        oldChunks.insert(chunk.get());
    std::vector<const Block*> candidates;
    for (const Ref<BlockList::Chunk>& chunk : after.chunks())
        if (oldChunks.erase(chunk.get()) == 0)
            for (const BlockList::Entry& entry : *chunk)
                candidates.push_back(&entry.block);
    std::unordered_map<BlockId, const Block*> old;
    for (const Ref<BlockList::Chunk>& chunk : before.chunks())
        if (oldChunks.contains(chunk.get()))
            for (const BlockList::Entry& entry : *chunk)
                old.emplace(entry.id, &entry.block);

    for (const Block* block : candidates) {
        const auto found = old.find(blockId(*block));
        if (found == old.end()) {
            checkBlock(*block, inBlock(ends, block == last));
            continue;
        }
        const Block* partner = found->second;
        old.erase(found); // a second block with this ID counts as new, so the duplicate is found
        if (!sameNode(*partner, *block))
            compareBlock(*partner, inBlock(endsBefore, partner == lastBefore), *block,
                         inBlock(ends, block == last));
    }
    for (const auto& [id, block] : old)
        leave(*block);

    // The old last block may be unchanged and yet no longer the last, where a section may end.
    if (ends == SectionEnds::LastParagraph && lastBefore) {
        const Block* now = after.find(blockId(*lastBefore));
        if (now && now != last && sameNode(*now, *lastBefore))
            checkBlock(*now, SectionEnds::Nowhere);
    }
}

void Validator::compareBlock(const Block& before, SectionEnds endsBefore, const Block& after,
                             SectionEnds ends) {
    const bool comparable = before.index() == after.index() && endsBefore == ends &&
                            std::visit([](const auto& node) { return node != nullptr; }, before) &&
                            std::visit([](const auto& node) { return node != nullptr; }, after);
    if (!comparable) {
        leave(before);
        checkBlock(after, ends);
        return;
    }
    std::visit(
        [&](const auto& node) {
            using Pointer = std::decay_t<decltype(node)>;
            using Node = typename Pointer::element_type;
            const Node& old = *std::get<Pointer>(before);
            if constexpr (std::is_same_v<Node, const Paragraph>) {
                changed_.insert(node->id);
                checker_.check(*node, ends != SectionEnds::Nowhere);
                markersMoved_ = markersMoved_ || markersOf(old) != markersOf(*node);
            } else {
                checker_.check(*node);
            }
            if constexpr (std::is_same_v<Node, const Table>) {
                compareNodes(
                    old.rows, node->rows, [this](const Row& a, const Row& b) { compareRows(a, b); },
                    [this](const Ref<Row>& row) { checkRow(row); });
            } else if constexpr (std::is_same_v<Node, const FieldBlock>) {
                compareBlocks(old.children, inFieldBlock(endsBefore), node->children, inFieldBlock(ends));
            } else if constexpr (std::is_same_v<Node, const Wrapper>) {
                compareBlocks(old.children, endsBefore, node->children, ends);
            }
        },
        after);
}

void Validator::compareRows(const Row& before, const Row& after) {
    checker_.check(after);
    compareNodes(
        before.cells, after.cells,
        [this](const Cell& a, const Cell& b) {
            checker_.check(b);
            compareBlocks(a.children, SectionEnds::Nowhere, b.children, SectionEnds::Nowhere);
        },
        [this](const Ref<Cell>& cell) { checkCell(cell); });
}

// Pairs rows or cells by ID, as compareBlocks does with blocks.
template <class Node, class Compare, class Check>
void Validator::compareNodes(const std::vector<Ref<Node>>& before, const std::vector<Ref<Node>>& after,
                             Compare compare, Check check) {
    std::unordered_map<BlockId, Ref<Node>> old;
    for (const Ref<Node>& node : before)
        if (node)
            old.emplace(node->id, node);
    for (const Ref<Node>& node : after) {
        const auto found = node ? old.find(node->id) : old.end();
        if (found == old.end()) {
            check(node);
            continue;
        }
        const Ref<Node> partner = found->second;
        old.erase(found);
        if (partner != node)
            compare(*partner, *node);
    }
    for (const auto& [id, node] : old)
        leave(node);
}

// Records what is no longer in its old place: anchors in it and field markers may have lost their partners.
void Validator::leave(const BlockList& blocks) {
    for (const Block& block : blocks)
        leave(block);
}

void Validator::leave(const Block& block) {
    walk(BlockList::Entry{blockId(block), block}, [this](BlockId id, const Paragraph* paragraph) {
        changed_.insert(id);
        markersMoved_ = markersMoved_ || (paragraph && !markersOf(*paragraph).empty());
    });
}

void Validator::leave(const Ref<Row>& row) {
    changed_.insert(row->id);
    for (const Ref<Cell>& cell : row->cells)
        if (cell)
            leave(cell);
}

void Validator::leave(const Ref<Cell>& cell) {
    changed_.insert(cell->id);
    leave(cell->children);
}

} // namespace

std::vector<Violation> validate(const Document& document) { return Validator(document).checkAll(); }

std::vector<Violation> validateTouched(const Document& before, const Document& after) {
    return Validator(after).checkSince(before);
}

} // namespace de
