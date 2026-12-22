#include "core/commands/draft.h"
#include "core/commands/slice.h"
#include "core/commands/slice_prepare.h"
#include "core/edit/block_path.h"

#include <cstdint>
#include <optional>
#include <utility>
#include <variant>

namespace de {

namespace {

// Moves the anchors in one paragraph to where its content has gone.
void moveAnchors(std::vector<AnchorRecord>& anchors, BlockId from, Position to) {
    for (AnchorRecord& record : anchors)
        for (Position* end : {&record.anchor.start, &record.anchor.end})
            if (end->block == from)
                *end = {to.block, to.offset + end->offset};
}

void addAll(Draft& draft, const std::vector<Step>& steps) {
    for (const Step& step : steps)
        draft.add(step);
}

// Puts text of one paragraph in the place of [from, to) of another one.
void pasteText(Draft& draft, PreparedSlice& slice, const Range& range) {
    const Paragraph& text = *std::get<Ref<Paragraph>>(slice.blocks.front());
    addAll(draft, slice.definitions);
    draft.add(ReplaceText{
        range.from.block, range.from.offset, range.to.offset, {text.text, text.runs, text.objects}});
    const Ref<Paragraph> now = findParagraph(draft.document(), range.from.block);
    if (slice.bringsProps && now) {
        ParagraphAttrs attrs = attrsOf(text);
        attrs.mark = now->mark; // as in joinOf()
        draft.add(SetBlockAttrs{now->id, attrs});
    }
    draft.moveCaret({range.from.block, range.from.offset + static_cast<std::uint32_t>(text.text.size())});
    moveAnchors(slice.anchors, text.id, range.from);
}

void join(Draft& draft, BlockId first, BlockId second) {
    const Ref<Paragraph> one = findParagraph(draft.document(), first);
    const Ref<Paragraph> two = findParagraph(draft.document(), second);
    if (one && two) // else a step has failed, and so will the transaction
        draft.add(joinOf(*one, *two));
}

// Puts blocks at the caret. What is before it in its paragraph stays there, and what is behind it comes after
// the blocks, also if that is nothing: so there is always a paragraph at the end.
void pasteBlocks(Draft& draft, PreparedSlice& slice, IdSource& ids) {
    const Position caret = draft.caret();
    const std::optional<BlockPath> path = findNode(draft.document(), caret.block);
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), caret.block);
    if (!path || !paragraph)
        return;
    addAll(draft, slice.definitions);
    const std::size_t index = path->levels.front().index;
    const bool isSplit = caret.offset > 0 || !mayGoFromStart(*path, slice.blocks.front());
    BlockId rest = caret.block;
    if (isSplit) {
        const ParagraphAttrs second = attrsOf(*paragraph);
        ParagraphAttrs first = second;
        first.mark = {first.mark.props, nullptr, nullptr};
        rest = ids.next<BlockId>();
        draft.add(SplitParagraph{caret.block, caret.offset, first, second, rest});
    }
    draft.add(ReplaceChildren{parentOf(*path), index + (isSplit ? 1 : 0), 0, slice.blocks});
    draft.moveCaret({rest, 0});
    if (slice.openEnd) {
        const Paragraph& last = *std::get<Ref<Paragraph>>(slice.blocks.back());
        draft.moveCaret({last.id, static_cast<std::uint32_t>(last.text.size())});
        join(draft, last.id, rest);
    }
    const auto* first = std::get_if<Ref<Paragraph>>(&slice.blocks.front());
    if (first && isSplit) {
        join(draft, caret.block, (*first)->id);
        moveAnchors(slice.anchors, (*first)->id, caret);
    }
}

} // namespace

Result<Transaction> pasteSlice(const EditContext& context, const Slice& slice, DropReport* dropped) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const auto& [from, to] = *range;
    Draft draft(context.document, from);
    if (!deleteStory(draft, *range))
        deleteRange(draft, *range);

    // The document after the deletion decides, so that a bookmark can take the place of itself. But that has
    // lost a control of which all text was selected.
    const Position caret = draft.caret();
    const bool isInOne = from.block == to.block;
    const bool asLine = isInOne ? isInControl(context.document, from.block, from.offset, to.offset)
                                : isInControl(draft.document(), caret.block, caret.offset, caret.offset);
    Result<PreparedSlice> result = prepareSlice(slice, draft.document(), caret, asLine, context.ids);
    if (!result)
        return result.error();
    PreparedSlice& prepared = result.value();
    const bool isText = prepared.isInline;
    // Also not inline: what was before the one open paragraph may have been left out.
    const bool isOnlyOpen = prepared.openEnd && prepared.blocks.size() == 1;
    const bool isNothing = prepared.blocks.empty() ||
                           (isOnlyOpen && std::get<Ref<Paragraph>>(prepared.blocks.front())->text.empty());
    if (isNothing)
        for (const AnchorRecord& record : prepared.anchors)
            countDropped(record, prepared.dropped);
    if (dropped)
        *dropped = prepared.dropped;
    if (isNothing)
        return Transaction{};

    if (isText && isInOne) { // in one step, so that anchors at its edges stay around the new text
        draft = Draft(context.document, from);
        pasteText(draft, prepared, *range);
        if (draft.touchesMarkers()) {
            for (const AnchorRecord& record : std::exchange(prepared.anchors, {}))
                draft.add(SetAnchor{record.anchor.id, record});
            deleteLoneMarkers(draft, context.document);
        }
    } else if (isText) {
        pasteText(draft, prepared, {caret, caret});
    } else {
        pasteBlocks(draft, prepared, context.ids);
    }
    Transaction transaction = draft.finish(UndoLabel::Paste);
    // Last, and not in the draft, where nothing needs them: each costs a walk through the document.
    for (AnchorRecord& record : prepared.anchors)
        transaction.steps.emplace_back(SetAnchor{record.anchor.id, std::move(record)});
    return transaction;
}

} // namespace de
