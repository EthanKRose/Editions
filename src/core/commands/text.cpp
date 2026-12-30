#include "core/commands/text.h"

#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/tables.h"
#include "core/edit/block_path.h"
#include "core/edit/mapping.h"
#include "core/edit/step.h"
#include "core/style/style_index.h"
#include "core/text/graphemes.h"
#include "core/text/legal_text.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace de {

namespace {

// Puts text that looks like `run` at a place in a paragraph, and the caret behind it.
void put(Draft& draft, Position at, std::u16string text, Run run) {
    const auto length = static_cast<std::uint32_t>(text.size());
    run.end = length;
    draft.add(ReplaceText{at.block, at.offset, at.offset, {std::move(text), {std::move(run)}, {}}});
    draft.moveCaret({at.block, at.offset + length});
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
bool deleteText(Draft& draft, Revisions& revisions, const Paragraph& paragraph, std::uint32_t caret,
                bool isBackwards, bool isWord) {
    const auto& [text, offsets] = visibleText(paragraph);
    const auto at = static_cast<std::size_t>(std::ranges::lower_bound(offsets, caret) - offsets.begin());
    if (at == (isBackwards ? 0 : text.size()))
        return false;
    const std::size_t first = !isBackwards ? at : isWord ? prevWord(text, at) : prevGrapheme(text, at);
    const std::size_t last = isBackwards ? at : isWord ? nextWord(text, at) : nextGrapheme(text, at);
    if (revisions.isOn()) // the caret passes what stays and is only marked
        draft.moveCaret({paragraph.id, isBackwards ? offsets[first] : offsets[last - 1] + 1});
    for (std::size_t i = last; i > first;) { // from the last piece between markers on, so that offsets stay
        const std::uint32_t end = offsets[i - 1] + 1;
        std::uint32_t begin = offsets[--i];
        while (i > first && offsets[i - 1] + 1 == begin)
            begin = offsets[--i];
        revisions.deleteRange(draft, {{paragraph.id, begin}, {paragraph.id, end}}, false);
    }
    return true;
}

// Deleting from the start or end of a paragraph outwards.
void deleteAtEdge(Draft& draft, Revisions& revisions, const Paragraph& paragraph, bool isBackwards) {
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
            if (revisions.isOn())
                draft.moveCaret(*place);
            revisions.deleteRange(draft, isBackwards ? Range{*place, edge} : Range{edge, *place}, false);
            return;
        }
        if (!std::holds_alternative<Ref<OpaqueBlock>>(neighbour))
            revisions.removeEmptyParagraph(draft, paragraph.id);
    }
    draft.moveCaret(*place);
}

// Whether the character counts for the user: it is no field marker and, with `overDeleted`, not marked as
// deleted.
bool isVisible(const Paragraph& paragraph, std::uint32_t offset, bool overDeleted) {
    return markerAt(paragraph, offset) == MarkerRole::None &&
           !(overDeleted && isDeleted(runAt(paragraph, offset)));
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
std::uint32_t splitAt(const Document& document, const Paragraph& paragraph, std::uint32_t caret,
                      bool overDeleted) {
    const auto length = static_cast<std::uint32_t>(paragraph.text.size());
    std::uint32_t result = caret;
    for (std::uint32_t i = caret; i < length; ++i) {
        if (isVisible(paragraph, i, overDeleted))
            return caret;
        const MarkerRole role = markerAt(paragraph, i);
        const bool isGone = overDeleted && isDeleted(runAt(paragraph, i));
        if (!isGone && role != MarkerRole::None && role != MarkerRole::FieldBegin)
            result = i + 1;
    }
    return isInControl(document, paragraph.id, result, result) ? length : result;
}

// Splits the paragraph at the draft's caret. The second half keeps the mark. If it has nothing visible, it is
// in the next style, or else typing in it goes on as it would have in the first; `chosen` is the formatting
// for that if it is not that of the surroundings, or null. `untracked` is the edit so far as it is without
// tracking, which decides how both halves look: the draft itself, but for deleted text before the caret.
void split(Draft& draft, const Draft& untracked, IdSource& ids, Revisions& revisions,
           const Ref<RunProps>& chosen) {
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), draft.caret().block);
    const Ref<Paragraph> like = findParagraph(untracked.document(), untracked.caret().block);
    if (!paragraph || !like)
        return;
    const bool isOn = revisions.isOn();
    const std::uint32_t caret = untracked.caret().offset;
    const auto length = static_cast<std::uint32_t>(like->text.size());
    // Behind a deleted end the text of the next paragraph goes on.
    const bool goesOn = isOn && like->mark.marks && like->mark.marks->deleted;
    const std::uint32_t place = splitAt(untracked.document(), *like, caret, isOn);
    // Behind the caret there may be field markers that are only marked as deleted here.
    const std::uint32_t offset = splitAt(draft.document(), *paragraph, draft.caret().offset, isOn);
    ParagraphAttrs first = attrsOf(*paragraph);
    first.mark = {first.mark.props, revisions.insertedMark(), nullptr};
    ParagraphAttrs second = revisions.formattedByEnter(attrsOf(*paragraph), like->props);
    std::uint32_t visible = place;
    while (visible < length && !isVisible(*like, visible, isOn))
        ++visible;
    if (visible == length && !goesOn) {
        first.mark.marks = revisions.insertedMark(paragraph->mark);
        if (const std::optional<StyleId> next = nextStyle(untracked.document(), *like)) {
            ParagraphProps plain;
            plain.style = next;
            second = revisions.formattedByEnter(attrsOf(*paragraph),
                                                std::make_shared<const ParagraphProps>(std::move(plain)));
            if (!isOn)
                second.propsChange = nullptr;
            second.mark = revisions.formattedByEnter(second.mark, emptyOf<RunProps>());
        } else {
            second.mark = revisions.formattedByEnter(
                second.mark, chosen ? chosen : newRunAt(*like, caret, caret, isOn).props);
        }
    }
    const BlockId newId = ids.next<BlockId>();
    draft.add(SplitParagraph{paragraph->id, offset, first, second, newId});
    draft.moveCaret({newId, 0});
}

} // namespace

Ref<RunProps> firstLook(const Document& document, const Range& range, bool overDeleted) {
    if (range.isEmpty())
        return nullptr; // without a walk through the story at each keystroke
    for (const Paragraph* paragraph : paragraphsIn(document, range)) {
        const std::uint32_t start = paragraph->id == range.from.block ? range.from.offset : 0;
        const auto end = paragraph->id == range.to.block ? range.to.offset
                                                         : static_cast<std::uint32_t>(paragraph->text.size());
        for (std::uint32_t i = start; i < end; ++i)
            if (isVisible(*paragraph, i, overDeleted) && !hasOwnLook(*paragraph, i, nullptr))
                return withoutSymbolFont(runAt(*paragraph, i).props);
    }
    return nullptr;
}

Draft replacedBy(const EditContext& context, const Range& range, bool isSelection,
                 const MakeContent& content) {
    const auto& [from, to] = range;
    Revisions revisions(context);
    // One step inside a paragraph, so that a content control around the old text stays around the new one.
    const bool isInside = from.block == to.block;
    const bool isOneStep = isInside && revisions.isReplaceable(*findParagraph(context.document, from.block),
                                                               from.offset, to.offset);
    Draft draft = isInside ? Draft(context.document, from)
                           : withoutRange(context.document, range, isSelection, revisions.isOn());
    Position at = draft.caret();
    std::uint32_t end = isInside ? to.offset : at.offset;
    // Read before anything is marked, so that new text looks as it does without tracking.
    Run run = newRunAt(*findParagraph(draft.document(), at.block), at.offset, end, revisions.isOn());
    if (context.typingProps)
        run.props = context.typingProps;
    else if (const Ref<RunProps> look = firstLook(context.document, range, revisions.isOn()))
        run.props = look;
    if (revisions.isOn() && !isOneStep) {
        draft = revisions.withMarks(range, isSelection, draft);
        at = draft.caret();
        end = at.offset;
    }
    const Ref<Paragraph> target = findParagraph(draft.document(), at.block);
    InlineSlice added = content(run.props);
    if (!added.runs.empty())
        run.props = added.runs.front().props;
    const auto length = static_cast<std::uint32_t>(added.text.size());
    run = revisions.inserted(*target, at.offset, end, std::move(run));
    run.end = length;
    added.runs = {std::move(run)};
    draft.add(ReplaceText{target->id, at.offset, end, std::move(added)});
    draft.moveCaret({target->id, at.offset + length});
    if (isOneStep)
        deleteLoneMarkers(draft, context.document);
    return draft;
}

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

Transaction insertText(const EditContext& context, std::u16string_view text,
                       std::optional<TextRange> replace) {
    const bool isSelection = !replace;
    if (isSelection && text.empty())
        if (const std::optional<Draft> cleared = withoutCells(context, context.tracking, false))
            return cleared->finish(UndoLabel::Typing);
    if (isSelection)
        if (std::optional<Transaction> result = inPlaceOfCells(
                context, [&text](const EditContext& first) { return insertText(first, text); }))
            return *std::move(result);
    const std::optional<Range> range =
        replace ? rangeBetween(context.document, replace->from, replace->to, Snap::SurrogatePair)
                : rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range || (text.empty() && range->isEmpty()))
        return {};
    if (text.empty()) {
        Revisions revisions(context);
        const Draft draft = withoutRange(context.document, *range, isSelection, revisions.isOn());
        return (revisions.isOn() ? revisions.withMarks(*range, isSelection, draft) : draft)
            .finish(UndoLabel::Typing);
    }
    return replacedBy(context, *range, isSelection,
                      [&text](const Ref<RunProps>& /*look*/) { return InlineSlice{typed(text), {}, {}}; })
        .finish(UndoLabel::Typing, CoalesceKey::Typing);
}

Transaction insertComposed(const EditContext& context, std::u16string_view text,
                           std::optional<TextRange> replace) {
    const auto ordered = [&context](Position a, Position b) {
        return rangeBetween(context.document, a, b, Snap::SurrogatePair);
    };
    const std::optional<Range> selected = ordered(context.selection.anchor, context.selection.head);
    const std::optional<Range> range = replace ? ordered(replace->from, replace->to) : std::nullopt;
    if (!range || !selected || selected->isEmpty())
        return insertText(context, text, replace);
    const std::optional<Range> before = ordered(range->from, selected->from);
    const std::optional<Range> behind = ordered(selected->to, range->to);
    if (!before || !behind || (before->from == range->from && behind->from == selected->to)) {
        // Cells are not what is between the ends of the text.
        if (selectedCells(context.document, context.selection))
            replace.reset();
        return insertText(context, text, replace);
    }

    Transaction result = insertText(context, u"");
    Document document = context.document;
    Mapping mapping;
    for (const Step& step : result.steps) {
        const Result<Applied> applied = applyStep(document, step);
        if (!applied.ok())
            return result; // Editor::run() says why
        mapping.append(applied.value().mapping);
    }
    const Position from = mapping.map(range->from, Gravity::Before).pos;
    const Position to = mapping.map(range->to, Gravity::After).pos;
    const Selection caret{from, from};
    Transaction added = insertText({document, caret, context.tracking, context.author, context.clock,
                                    context.ids, context.typingProps, context.wallClock},
                                   text, TextRange{from, range->isEmpty() ? from : to});
    std::ranges::move(added.steps, std::back_inserter(result.steps));
    if (added.selectionAfter)
        result.selectionAfter = added.selectionAfter;
    return result;
}

Transaction deleteSelection(const EditContext& context, DeleteUnit unit) {
    const Document& document = context.document;
    const bool isBackwards = unit == DeleteUnit::GraphemeBefore || unit == DeleteUnit::WordBefore;
    if (const std::optional<Draft> cleared = withoutCells(context, context.tracking, !isBackwards))
        return cleared->finish(UndoLabel::Deletion);
    const std::optional<Range> range =
        rangeBetween(document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    const bool isWord = unit == DeleteUnit::WordBefore || unit == DeleteUnit::WordAfter;
    Revisions revisions(context);
    Draft draft(document, range->from);
    if (!range->isEmpty()) {
        if (revisions.isOn() && !isBackwards)
            draft.moveCaret(range->to);
        revisions.deleteRange(draft, *range, true);
        return draft.finish(UndoLabel::Deletion);
    }
    const Ref<Paragraph> paragraph = findParagraph(document, range->from.block);
    if (!deleteText(draft, revisions, *paragraph, range->from.offset, isBackwards, isWord)) {
        const auto plain = isBackwards ? withoutList(document, *paragraph) : std::nullopt;
        if (plain)
            draft.add(SetBlockAttrs{
                paragraph->id,
                revisions.formatted(document, *paragraph, std::make_shared<const ParagraphProps>(*plain))});
        else
            deleteAtEdge(draft, revisions, *paragraph, isBackwards);
    }
    return draft.finish(UndoLabel::Deletion);
}

Draft paragraphEndedAt(const EditContext& context, const Range& range, const Draft& untracked) {
    Revisions revisions(context);
    const Position caret = untracked.caret();
    Draft draft =
        revisions.isOn() && !range.isEmpty() ? revisions.withMarks(range, true, untracked) : untracked;
    const Ref<RunProps> look =
        context.typingProps ? context.typingProps : firstLook(context.document, range, revisions.isOn());
    if (isInControl(untracked.document(), caret.block, caret.offset, caret.offset)) {
        const Ref<Paragraph> paragraph = findParagraph(untracked.document(), caret.block);
        Run run = newRunAt(*paragraph, caret.offset, caret.offset, revisions.isOn());
        if (look)
            run.props = look;
        const Position at = draft.caret();
        const Ref<Paragraph> target = findParagraph(draft.document(), at.block);
        put(draft, at, u"\n", revisions.inserted(*target, at.offset, at.offset, std::move(run)));
    } else {
        if (revisions.isOn()) // all that is before the caret in such a control is marked as deleted
            leaveControls(draft);
        split(draft, untracked, context.ids, revisions, look);
    }
    return draft;
}

Transaction splitParagraph(const EditContext& context) {
    // Not by itself, since in an empty list item it would only end the list.
    if (std::optional<Transaction> result = inPlaceOfCells(context, [](const EditContext& first) {
            const Position caret = first.selection.head;
            return paragraphEndedAt(first, {caret, caret}, Draft(first.document, caret))
                .finish(UndoLabel::ParagraphSplit);
        }))
        return *std::move(result);
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return {};
    Revisions revisions(context);
    Draft untracked = withoutRange(context.document, *range, true, revisions.isOn());
    const Ref<Paragraph> paragraph = findParagraph(untracked.document(), untracked.caret().block);
    if (range->isEmpty() && revisions.isEmpty(*paragraph)) {
        if (const std::optional<ParagraphProps> props = outdented(context.document, *paragraph)) {
            untracked.add(SetBlockAttrs{paragraph->id,
                                        revisions.formatted(context.document, *paragraph,
                                                            std::make_shared<const ParagraphProps>(*props))});
            return untracked.finish(UndoLabel::ParagraphSplit);
        }
    }
    return paragraphEndedAt(context, *range, untracked).finish(UndoLabel::ParagraphSplit);
}

} // namespace de
