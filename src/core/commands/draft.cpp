#include "core/commands/draft.h"

#include "core/edit/block_path.h"
#include "core/model/walk.h"
#include "core/text/graphemes.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <type_traits>
#include <utility>
#include <variant>

namespace de {

namespace {

bool hasMarkers(const std::vector<InlineObject>& objects) {
    return std::ranges::any_of(objects, [](const InlineObject& object) {
        if (const auto* opaque = std::get_if<Ref<OpaqueInline>>(&object))
            return (*opaque)->role != MarkerRole::None;
        const auto* field = std::get_if<Ref<Field>>(&object);
        return field && hasMarkers((*field)->cached.objects);
    });
}

// Calls visit(objects) for each list of them in the content that a step took out, as its inverse holds it.
template <class Visit> void eachTaken(const Step& inverse, const Visit& visit) {
    if (const auto* text = std::get_if<ReplaceText>(&inverse)) {
        visit(text->slice.objects);
    } else if (const auto* children = std::get_if<ReplaceChildren>(&inverse)) {
        walkChildren(children->newChildren, [&visit](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                visit(paragraph->objects);
        });
    }
}

// Whether a step took away paragraphs that end a section, by its inverse.
bool tookSectionEnd(const Step& inverse) {
    if (const auto* split = std::get_if<SplitParagraph>(&inverse))
        return split->firstHalf.mark.sectionBreak != nullptr;
    bool found = false;
    if (const auto* children = std::get_if<ReplaceChildren>(&inverse))
        walkChildren(children->newChildren, [&found](BlockId /*id*/, const Paragraph* paragraph) {
            found = found || (paragraph && paragraph->mark.sectionBreak);
        });
    return found;
}

// Reading order: where the two ways down from the story part.
bool isBefore(const BlockPath& a, const BlockPath& b) {
    const auto index = [](const BlockPath::Level& level) { return level.index; };
    return std::ranges::lexicographical_compare(a.levels.rbegin(), a.levels.rend(), b.levels.rbegin(),
                                                b.levels.rend(), {}, index, index);
}

// The inline object at the offset, or null if there is another character.
const InlineObject* objectAt(const Paragraph& paragraph, std::uint32_t offset) {
    const std::u16string_view text = paragraph.text;
    if (text[offset] != objectCharacter)
        return nullptr;
    const auto index = std::ranges::count(text.substr(0, offset), objectCharacter);
    return &paragraph.objects[static_cast<std::size_t>(index)];
}

// Calls use(before, after) with the paragraphs around this one in its story, each null if there is none.
template <class Use> auto withNeighbours(const Document& document, BlockId paragraph, const Use& use) {
    const Paragraph* before = nullptr;
    const Paragraph* after = nullptr;
    if (const std::optional<BlockPath> path = findNode(document, paragraph)) {
        bool isPast = false;
        walk(path->story->blocks, [&](BlockId id, const Paragraph* each) {
            if (id == paragraph)
                isPast = true;
            else if (each && !isPast)
                before = each;
            else if (each && !after)
                after = each;
        });
    }
    return use(before, after);
}

} // namespace

void Draft::add(const Step& step) {
    steps_.push_back(step);
    const Result<Applied> applied = applyStep(document_, step);
    if (!applied)
        return;
    caret_ = applied.value().mapping.map(caret_, Gravity::Before).pos;
    eachTaken(applied.value().inverse, [this](const std::vector<InlineObject>& objects) {
        touchesMarkers_ = touchesMarkers_ || hasMarkers(objects);
        eachNote(objects, [this](const NoteRef& note) { lostNotes_.insert(note.story); });
    });
    losesSection_ = losesSection_ || tookSectionEnd(applied.value().inverse);
    if (const auto* join = std::get_if<JoinParagraphs>(&step)) {
        moveSectionEnd(join->first, join->second);
    } else if (const auto* split = std::get_if<SplitParagraph>(&step)) {
        moveSectionEnd(split->newId, split->block);
        sectionEnds_[split->block].reset(); // a break that it gets is a new one
    }
}

std::optional<BlockId> Draft::sectionEndOf(BlockId now) const {
    const auto found = sectionEnds_.find(now);
    return found == sectionEnds_.end() ? now : found->second;
}

void Draft::dropNotes() {
    if (lostNotes_.empty())
        return;
    for (const Ref<Story>& story : document_.stories->all())
        walk(story->blocks, [this](BlockId /*id*/, const Paragraph* paragraph) {
            if (paragraph)
                eachNote(paragraph->objects, [this](const NoteRef& note) { lostNotes_.erase(note.story); });
        });
    for (const StoryId id : std::exchange(lostNotes_, {}))
        if (const Ref<Story> note = document_.stories->find(id); note && note->kind == StoryKind::Footnote)
            add(SetPart{RemoveStory{id}});
}

Transaction Draft::finish(UndoLabel label, CoalesceKey coalesce) const {
    if (losesSection_ || !lostNotes_.empty()) {
        Draft kept = *this;
        kept.keepHeaders();
        kept.dropNotes();
        return kept.finish(label, coalesce);
    }
    Position caret = caret_;
    if (const Ref<Paragraph> paragraph = findParagraph(document_, caret.block))
        if (clusterStart(paragraph->text, caret.offset) != caret.offset)
            caret.offset = static_cast<std::uint32_t>(nextGrapheme(paragraph->text, caret.offset));
    return {steps_, Selection{caret, caret}, label, coalesce};
}

Ref<Paragraph> findParagraph(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    const auto* paragraph = path ? std::get_if<Ref<Paragraph>>(&path->levels.front().node) : nullptr;
    return paragraph ? *paragraph : nullptr;
}

std::uint32_t clusterStart(std::u16string_view text, std::uint32_t offset) {
    if (offset >= text.size())
        return static_cast<std::uint32_t>(text.size());
    const std::size_t start = prevGrapheme(text, offset);
    return offset == 0 || nextGrapheme(text, start) == offset ? offset : static_cast<std::uint32_t>(start);
}

std::optional<Range> rangeBetween(const Document& document, Position a, Position b, Snap snap) {
    const std::optional<BlockPath> pathA = findNode(document, a.block);
    if (!pathA)
        return {};
    const std::optional<BlockPath> pathB = a.block == b.block ? pathA : findNode(document, b.block);
    if (!pathB || pathA->story != pathB->story)
        return {};
    const auto moveOut = [snap](const BlockPath& path, Position& position) {
        const auto* paragraph = std::get_if<Ref<Paragraph>>(&path.levels.front().node);
        if (!paragraph)
            return false;
        const std::u16string& text = (*paragraph)->text;
        if (snap == Snap::Cluster)
            position.offset = clusterStart(text, position.offset);
        else if (position.offset > text.size())
            position.offset = static_cast<std::uint32_t>(text.size());
        else if (insideSurrogatePair(text, position.offset))
            --position.offset;
        return true;
    };
    if (!moveOut(*pathA, a) || !moveOut(*pathB, b))
        return {};
    const bool isReversed = a.block == b.block ? b.offset < a.offset : isBefore(*pathB, *pathA);
    return isReversed ? Range{b, a} : Range{a, b};
}

std::vector<const Paragraph*> paragraphsIn(const Document& document, const Range& range) {
    std::vector<const Paragraph*> result;
    const std::optional<BlockPath> path = findNode(document, range.from.block);
    if (!path)
        return result;
    bool isPast = false;
    walk(path->story->blocks, [&](BlockId id, const Paragraph* paragraph) {
        if (paragraph && !isPast && (!result.empty() || id == range.from.block)) {
            result.push_back(paragraph);
            isPast = id == range.to.block;
        }
    });
    return result;
}

std::optional<Position> placeAfter(const Document& document, BlockId paragraph) {
    return withNeighbours(document, paragraph, [](const Paragraph* /*before*/, const Paragraph* after) {
        return after ? std::optional(Position{after->id, 0}) : std::nullopt;
    });
}

std::optional<Position> placeBefore(const Document& document, BlockId paragraph) {
    return withNeighbours(document, paragraph, [](const Paragraph* before, const Paragraph* /*after*/) {
        return before ? std::optional(Position{before->id, static_cast<std::uint32_t>(before->text.size())})
                      : std::nullopt;
    });
}

std::size_t nestingOf(const BlockPath& path) {
    return static_cast<std::size_t>(std::ranges::count_if(path.levels, [](const BlockPath::Level& level) {
        return std::holds_alternative<Ref<Table>>(level.node) ||
               std::holds_alternative<Ref<Wrapper>>(level.node) ||
               std::holds_alternative<Ref<FieldBlock>>(level.node);
    }));
}

Ref<Paragraph> previousSibling(const Document& document, BlockId id) {
    const std::optional<BlockPath> path = findNode(document, id);
    if (!path || path->levels.front().index == 0)
        return nullptr;
    const auto* previous = std::get_if<Ref<Paragraph>>(&path->siblings()->at(path->levels.front().index - 1));
    return previous ? *previous : nullptr;
}

bool isDeleted(const Run& run) { return run.marks && run.marks->deleted; }

bool isAllDeleted(const Paragraph& paragraph) { return std::ranges::all_of(paragraph.runs, isDeleted); }

const Run& runAt(const Paragraph& paragraph, std::uint32_t offset) {
    return *std::ranges::upper_bound(paragraph.runs, offset, {}, &Run::end);
}

MarkerRole markerAt(const Paragraph& paragraph, std::uint32_t offset) {
    const InlineObject* object = objectAt(paragraph, offset);
    const auto* opaque = object ? std::get_if<Ref<OpaqueInline>>(object) : nullptr;
    return opaque ? (*opaque)->role : MarkerRole::None;
}

bool hasOwnLook(const Paragraph& paragraph, std::uint32_t offset, const Ref<Link>& around) {
    const Ref<Link>& link = runAt(paragraph, offset).link;
    if (link && link != around)
        return true;
    const InlineObject* object = objectAt(paragraph, offset);
    return object && std::holds_alternative<Ref<NoteRef>>(*object);
}

bool isInControl(const Document& document, BlockId paragraph, std::uint32_t from, std::uint32_t to) {
    return std::ranges::any_of(document.anchors->anchors(), [&](const Anchor& anchor) {
        const std::uint32_t start = anchor.start.offset;
        const std::uint32_t end = anchor.end.offset;
        return anchor.kind == AnchorKind::InlineWrapper && anchor.start.block == paragraph &&
               (from == to ? start < from && to < end : start <= from && to <= end);
    });
}

Ref<RunProps> withoutSymbolFont(const Ref<RunProps>& props) {
    if (!props || !props->symbolFont)
        return props;
    RunProps result = *props;
    result.symbolFont.reset();
    return std::make_shared<const RunProps>(std::move(result));
}

Run newRunAt(const Paragraph& paragraph, std::uint32_t from, std::uint32_t to, bool overDeleted) {
    const auto length = static_cast<std::uint32_t>(paragraph.text.size());
    const auto isPassed = [&paragraph, overDeleted](std::uint32_t offset) {
        return overDeleted && isDeleted(runAt(paragraph, offset));
    };
    const auto isMarker = [&paragraph, &isPassed](std::uint32_t offset) {
        return isPassed(offset) || markerAt(paragraph, offset) != MarkerRole::None;
    };
    while (from > 0 && isPassed(from - 1))
        --from;
    while (to < length && isPassed(to))
        ++to;
    Run result;
    if (from > 0 && to < length && runAt(paragraph, from - 1).link == runAt(paragraph, to).link)
        result.link = runAt(paragraph, to).link;
    while (from > 0 && isMarker(from - 1))
        --from;
    while (to < length && isMarker(to))
        ++to;
    if (from == 0) {
        result.props = to < length ? withoutSymbolFont(runAt(paragraph, to).props) : paragraph.mark.props;
        return result;
    }
    while (from > 0 && (isMarker(from - 1) || hasOwnLook(paragraph, from - 1, result.link)))
        --from;
    result.props = from > 0 ? withoutSymbolFont(runAt(paragraph, from - 1).props) : emptyOf<RunProps>();
    return result;
}

Ref<Paragraph> emptyWith(BlockId id) {
    Paragraph result;
    result.id = id;
    return std::make_shared<const Paragraph>(std::move(result));
}

void replaceRows(Draft& draft, BlockId id, const std::vector<Ref<Row>>& rows) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    if (!path)
        return;
    if (!rows.empty()) {
        const std::size_t count = std::get<Ref<Table>>(path->levels.front().node)->rows.size();
        draft.add(ReplaceChildren{id, 0, count, rows});
        return;
    }
    std::vector<Block> rest;
    if (path->siblings()->size() == 1) { // no story or container may be empty
        rest.emplace_back(emptyWith(id));
    }
    draft.add(ReplaceChildren{parentOf(*path), path->levels.front().index, 1, rest});
}

} // namespace de
