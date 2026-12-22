#include "core/commands/text.h"

#include "core/commands/draft.h"
#include "core/edit/block_path.h"
#include "core/style/style_index.h"
#include "core/text/graphemes.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// Text as a document may hold it, with line breaks for line ends.
std::u16string typed(std::u16string_view text) {
    std::u16string result;
    result.reserve(text.size());
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != u'\r')
            result += text[i];
        else if (i + 1 == text.size() || text[i + 1] != u'\n')
            result += u'\n';
    }
    return legalText(result);
}

// Replaces [from, to) of a paragraph by text that looks like `run`, and puts the caret behind it.
void put(Draft& draft, const Paragraph& paragraph, std::uint32_t from, std::uint32_t to, std::u16string text,
         Run run) {
    const auto length = static_cast<std::uint32_t>(text.size());
    run.end = length;
    draft.add(ReplaceText{paragraph.id, from, to, {std::move(text), {std::move(run)}, {}}});
    draft.moveCaret({paragraph.id, from + length});
}

ParagraphAttrs withProps(const Paragraph& paragraph, ParagraphProps props) {
    ParagraphAttrs result = attrsOf(paragraph);
    result.props = std::make_shared<const ParagraphProps>(std::move(props));
    return result;
}

// The text of a paragraph without field markers, over which the caret steps, and where each unit of it is.
struct VisibleText {
    std::u16string text;
    std::vector<std::uint32_t> offsets;
};

VisibleText visibleText(const Paragraph& paragraph) {
    VisibleText result;
    std::size_t object = 0;
    for (std::uint32_t i = 0; i < paragraph.text.size(); ++i) {
        if (paragraph.text[i] == objectCharacter) {
            const auto* opaque = std::get_if<Ref<OpaqueInline>>(&paragraph.objects[object++]);
            if (opaque && (*opaque)->role != MarkerRole::None)
                continue;
        }
        result.text += paragraph.text[i];
        result.offsets.push_back(i);
    }
    return result;
}

// Deletes a word or cluster next to the caret, but no markers in it. Returns false if none is before the
// edge.
bool deleteText(Draft& draft, const Paragraph& paragraph, std::uint32_t caret, bool isBackwards,
                bool isWord) {
    const auto& [text, offsets] = visibleText(paragraph);
    const auto at = static_cast<std::size_t>(std::ranges::lower_bound(offsets, caret) - offsets.begin());
    if (at == (isBackwards ? 0 : text.size()))
        return false;
    const std::size_t first = !isBackwards ? at : isWord ? prevWord(text, at) : prevGrapheme(text, at);
    const std::size_t last = isBackwards ? at : isWord ? nextWord(text, at) : nextGrapheme(text, at);
    for (std::size_t i = last; i > first;) { // from the last piece between markers on, so that offsets stay
        const std::uint32_t end = offsets[i - 1] + 1;
        std::uint32_t begin = offsets[--i];
        while (i > first && offsets[i - 1] + 1 == begin)
            begin = offsets[--i];
        deleteRange(draft, {{paragraph.id, begin}, {paragraph.id, end}});
    }
    return true;
}

// Deleting from the start or end of a paragraph outwards.
void deleteAtEdge(Draft& draft, const Paragraph& paragraph, bool isBackwards) {
    const Document& document = draft.document();
    const std::optional<Position> place =
        isBackwards ? placeBefore(document, paragraph.id) : placeAfter(document, paragraph.id);
    const std::optional<BlockPath> path = findNode(document, paragraph.id);
    if (!place || !path)
        return;
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index;
    const bool hasNeighbour = isBackwards ? index > 0 : index + 1 < siblings.size();
    if (hasNeighbour) {
        const Block& neighbour = siblings.at(isBackwards ? index - 1 : index + 1);
        if (std::holds_alternative<Ref<Paragraph>>(neighbour)) {
            const Position edge{paragraph.id,
                                isBackwards ? 0 : static_cast<std::uint32_t>(paragraph.text.size())};
            deleteRange(draft, isBackwards ? Range{*place, edge} : Range{edge, *place});
            return;
        }
        if (!std::holds_alternative<Ref<OpaqueBlock>>(neighbour))
            removeEmptyParagraph(draft, paragraph.id);
    }
    draft.moveCaret(*place);
}

// How the first selected character looks that is in no link and neither a note reference nor a field marker,
// or null if there is none.
Ref<RunProps> firstLook(const Document& document, const Range& range) {
    if (range.isEmpty())
        return nullptr; // without a walk through the story at each keystroke
    for (const Paragraph* paragraph : paragraphsIn(document, range)) {
        const std::uint32_t start = paragraph->id == range.from.block ? range.from.offset : 0;
        const auto end = paragraph->id == range.to.block ? range.to.offset
                                                         : static_cast<std::uint32_t>(paragraph->text.size());
        for (std::uint32_t i = start; i < end; ++i)
            if (markerAt(*paragraph, i) == MarkerRole::None && !hasOwnLook(*paragraph, i, nullptr))
                return runAt(*paragraph, i).props;
    }
    return nullptr;
}

// Whether the place is strictly inside an inline content control.
bool isInControl(const Document& document, Position place) {
    return std::ranges::any_of(document.anchors->anchors(), [place](const Anchor& anchor) {
        return anchor.kind == AnchorKind::InlineWrapper && anchor.start.block == place.block &&
               anchor.start.offset < place.offset && place.offset < anchor.end.offset;
    });
}

// The paragraph style that follows this paragraph's own, or nothing if that is the same one or none.
std::optional<StyleId> nextStyle(const Document& document, const Paragraph& paragraph) {
    const StyleIndex styles(*document.styles);
    const Style* own = styles.find(paragraph.props->style.value_or(StyleId()), StyleKind::Paragraph);
    if (!own)
        own = styles.fallback(StyleKind::Paragraph);
    if (!own || !own->next || *own->next == own->id || !styles.find(*own->next, StyleKind::Paragraph))
        return {};
    return own->next;
}

// Where Enter at this place splits the paragraph. If only field markers follow, that is behind those that end
// something, so that a field stays in one piece and the new paragraph is not in it.
std::uint32_t splitAt(const Document& document, const Paragraph& paragraph, std::uint32_t caret) {
    const auto length = static_cast<std::uint32_t>(paragraph.text.size());
    std::uint32_t result = caret;
    for (std::uint32_t i = caret; i < length; ++i) {
        const MarkerRole role = markerAt(paragraph, i);
        if (role == MarkerRole::None)
            return caret;
        if (role != MarkerRole::FieldBegin)
            result = i + 1;
    }
    return isInControl(document, {paragraph.id, result}) ? length : result;
}

// Splits the paragraph at the caret. The second half keeps the mark. If it has nothing visible, it is in the
// next style, or else typing in it goes on as it would have in the first; `chosen` is the formatting for that
// if it is not that of the surroundings, or null.
void split(Draft& draft, IdSource& ids, const Paragraph& paragraph, const Ref<RunProps>& chosen) {
    const std::uint32_t caret = draft.caret().offset;
    const std::uint32_t offset = splitAt(draft.document(), paragraph, caret);
    ParagraphAttrs first = attrsOf(paragraph);
    ParagraphAttrs second = first;
    first.mark = {first.mark.props, nullptr, nullptr};
    std::uint32_t visible = offset;
    while (visible < paragraph.text.size() && markerAt(paragraph, visible) != MarkerRole::None)
        ++visible;
    if (visible == paragraph.text.size()) {
        if (const std::optional<StyleId> next = nextStyle(draft.document(), paragraph)) {
            ParagraphProps plain;
            plain.style = next;
            second.props = std::make_shared<const ParagraphProps>(std::move(plain));
            second.propsChange = nullptr;
            second.mark.props = emptyOf<RunProps>();
        } else {
            second.mark.props = chosen ? chosen : newRunAt(paragraph, caret, caret).props;
        }
    }
    const BlockId newId = ids.next<BlockId>();
    draft.add(SplitParagraph{paragraph.id, offset, first, second, newId});
    draft.moveCaret({newId, 0});
}

} // namespace

Transaction insertText(const EditContext& context, std::u16string_view text,
                       std::optional<TextRange> replace) {
    const std::optional<Range> range =
        replace ? rangeBetween(context.document, replace->from, replace->to, Snap::SurrogatePair)
                : rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range || (text.empty() && range->isEmpty()))
        return {};
    const auto& [from, to] = *range;

    Draft draft(context.document, from);
    const bool isCleared = !replace && deleteStory(draft, *range);
    // One step inside a paragraph, so that a content control around the old text stays around the new one.
    const bool isOneStep = !isCleared && !text.empty() && from.block == to.block;
    if (!isCleared && !isOneStep)
        deleteRange(draft, *range);
    if (!text.empty()) {
        const Position at = draft.caret();
        const Ref<Paragraph> target = findParagraph(draft.document(), at.block);
        const std::uint32_t end = isOneStep ? to.offset : at.offset;
        Run run = newRunAt(*target, at.offset, end);
        if (context.typingProps)
            run.props = context.typingProps;
        else if (const Ref<RunProps> look = firstLook(context.document, *range))
            run.props = look;
        put(draft, *target, at.offset, end, typed(text), std::move(run));
        if (isOneStep)
            deleteLoneMarkers(draft, context.document);
    }
    return draft.finish(UndoLabel::Typing, text.empty() ? CoalesceKey::None : CoalesceKey::Typing);
}

Transaction deleteSelection(const EditContext& context, DeleteUnit unit) {
    const Document& document = context.document;
    const std::optional<Range> range =
        rangeBetween(document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    Draft draft(document, range->from);
    if (!range->isEmpty()) {
        if (!deleteStory(draft, *range))
            deleteRange(draft, *range);
        return draft.finish(UndoLabel::Deletion);
    }
    const Ref<Paragraph> paragraph = findParagraph(document, range->from.block);
    const bool isBackwards = unit == DeleteUnit::GraphemeBefore || unit == DeleteUnit::WordBefore;
    const bool isWord = unit == DeleteUnit::WordBefore || unit == DeleteUnit::WordAfter;
    if (!deleteText(draft, *paragraph, range->from.offset, isBackwards, isWord)) {
        const auto plain = isBackwards ? withoutList(document, *paragraph) : std::nullopt;
        if (plain)
            draft.add(SetBlockAttrs{paragraph->id, withProps(*paragraph, *plain)});
        else
            deleteAtEdge(draft, *paragraph, isBackwards);
    }
    return draft.finish(UndoLabel::Deletion);
}

Transaction splitParagraph(const EditContext& context) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    Draft draft(context.document, range->from);
    if (!deleteStory(draft, *range))
        deleteRange(draft, *range);
    const Position caret = draft.caret();
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), caret.block);
    if (range->isEmpty() && paragraph->text.empty()) {
        if (const std::optional<ParagraphProps> props = outdented(context.document, *paragraph)) {
            draft.add(SetBlockAttrs{paragraph->id, withProps(*paragraph, *props)});
            return draft.finish(UndoLabel::ParagraphSplit);
        }
    }
    const Ref<RunProps> look =
        context.typingProps ? context.typingProps : firstLook(context.document, *range);
    if (isInControl(draft.document(), caret)) {
        Run run = newRunAt(*paragraph, caret.offset, caret.offset);
        if (look)
            run.props = look;
        put(draft, *paragraph, caret.offset, caret.offset, u"\n", std::move(run));
    } else {
        split(draft, context.ids, *paragraph, look);
    }
    return draft.finish(UndoLabel::ParagraphSplit);
}

} // namespace de
