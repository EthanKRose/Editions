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

// The range that goes for one unit at the caret, or where the caret moves instead.
std::variant<Range, Position> unitAt(const Document& document, const Paragraph& paragraph,
                                     std::uint32_t offset, DeleteUnit unit) {
    const Position caret{paragraph.id, offset};
    const auto to = [&paragraph](std::size_t end) {
        return Position{paragraph.id, static_cast<std::uint32_t>(end)};
    };
    const std::u16string& text = paragraph.text;
    const bool isBackwards = unit == DeleteUnit::GraphemeBefore || unit == DeleteUnit::WordBefore;
    const bool isWord = unit == DeleteUnit::WordBefore || unit == DeleteUnit::WordAfter;
    if (isBackwards && offset > 0)
        return Range{to(isWord ? prevWord(text, offset) : prevGrapheme(text, offset)), caret};
    if (!isBackwards && offset < text.size())
        return Range{caret, to(isWord ? nextWord(text, offset) : nextGrapheme(text, offset))};

    const std::optional<Position> place =
        isBackwards ? placeBefore(document, paragraph.id) : placeAfter(document, paragraph.id);
    const std::optional<BlockPath> path = findNode(document, paragraph.id);
    if (!place || !path)
        return caret;
    // The nearest paragraph may be in another container, or behind an opaque block.
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index;
    const std::size_t neighbour = siblings.indexOf(place->block);
    if (neighbour == siblings.size() || (isBackwards ? neighbour + 1 != index : neighbour != index + 1))
        return *place;
    return isBackwards ? Range{*place, caret} : Range{caret, *place};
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

// Splits the paragraph at the caret. The second half keeps the mark, and is in the next style if it is empty.
void split(Draft& draft, IdSource& ids, const Paragraph& paragraph) {
    const std::uint32_t offset = draft.caret().offset;
    ParagraphAttrs first = attrsOf(paragraph);
    ParagraphAttrs second = first;
    first.mark = {first.mark.props, nullptr, nullptr};
    if (offset == paragraph.text.size()) {
        if (const std::optional<StyleId> next = nextStyle(draft.document(), paragraph)) {
            ParagraphProps plain;
            plain.style = next;
            second.props = std::make_shared<const ParagraphProps>(std::move(plain));
            second.propsChange = nullptr;
            second.mark.props = emptyOf<RunProps>();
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
    const Ref<Paragraph> old = findParagraph(context.document, from.block);

    // One step inside a paragraph, so that a content control around the old text stays around the new one.
    const bool isOneStep = !text.empty() && from.block == to.block;
    Draft draft(context.document, from);
    if (!isOneStep)
        deleteRange(draft, *range);
    if (!text.empty()) {
        const Position at = draft.caret();
        const Ref<Paragraph> target = isOneStep ? old : findParagraph(draft.document(), at.block);
        const std::uint32_t end = isOneStep ? to.offset : at.offset;
        Run run = newRunAt(*target, at.offset, end);
        if (context.typingProps)
            run.props = context.typingProps;
        else if (replace && from.offset < old->text.size() && !range->isEmpty())
            run.props = newRunAt(*old, from.offset + 1, from.offset + 1).props;
        put(draft, *target, at.offset, end, typed(text), std::move(run));
        if (isOneStep)
            deleteLoneMarkers(draft, context.document);
    }
    return draft.finish(UndoLabel::Typing, text.empty() ? CoalesceKey::None : CoalesceKey::Typing);
}

Transaction deleteSelection(const EditContext& context, DeleteUnit unit) {
    const Document& document = context.document;
    std::optional<Range> range = rangeBetween(document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    if (range->isEmpty()) {
        const Position caret = range->from;
        const Ref<Paragraph> paragraph = findParagraph(document, caret.block);
        Draft draft(document, caret);
        if (caret.offset == 0 && (unit == DeleteUnit::GraphemeBefore || unit == DeleteUnit::WordBefore)) {
            if (const std::optional<ParagraphProps> plain = withoutList(document, *paragraph)) {
                draft.add(SetBlockAttrs{paragraph->id, withProps(*paragraph, *plain)});
                return draft.finish(UndoLabel::Deletion);
            }
        }
        const auto target = unitAt(document, *paragraph, caret.offset, unit);
        if (const auto* place = std::get_if<Position>(&target)) {
            draft.moveCaret(*place);
            return draft.finish(UndoLabel::Deletion);
        }
        range = std::get<Range>(target);
    }
    Draft draft(document, range->from);
    deleteRange(draft, *range);
    return draft.finish(UndoLabel::Deletion);
}

Transaction splitParagraph(const EditContext& context) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    Draft draft(context.document, range->from);
    deleteRange(draft, *range);
    const Position caret = draft.caret();
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), caret.block);
    if (range->isEmpty() && paragraph->text.empty()) {
        if (const std::optional<ParagraphProps> plain = withoutList(context.document, *paragraph)) {
            draft.add(SetBlockAttrs{paragraph->id, withProps(*paragraph, *plain)});
            return draft.finish(UndoLabel::ParagraphSplit);
        }
    }
    if (isInControl(draft.document(), caret))
        put(draft, *paragraph, caret.offset, caret.offset, u"\n",
            newRunAt(*paragraph, caret.offset, caret.offset));
    else
        split(draft, context.ids, *paragraph);
    return draft.finish(UndoLabel::ParagraphSplit);
}

} // namespace de
