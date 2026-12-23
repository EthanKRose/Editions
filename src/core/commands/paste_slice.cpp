#include "core/commands/cell_selection.h"
#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/commands/slice.h"
#include "core/commands/slice_prepare.h"
#include "core/derived/field_instruction.h"
#include "core/edit/block_path.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <unordered_set>
#include <utility>
#include <variant>
#include <vector>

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
void pasteText(Draft& draft, PreparedSlice& slice, const Range& range, Revisions& revisions) {
    const Paragraph& text = *std::get<Ref<Paragraph>>(slice.blocks.front());
    const Ref<Paragraph> target = findParagraph(draft.document(), range.from.block);
    std::vector<Run> runs = text.runs;
    for (Run& run : runs)
        run = revisions.inserted(*target, range.from.offset, range.to.offset, std::move(run));
    addAll(draft, slice.definitions);
    draft.add(ReplaceText{
        range.from.block, range.from.offset, range.to.offset, {text.text, std::move(runs), text.objects}});
    if (slice.bringsProps) // but not the mark, as in joinOf()
        draft.add(SetBlockAttrs{target->id, revisions.formatted(attrsOf(*target), text.props)});
    draft.moveCaret({range.from.block, range.from.offset + static_cast<std::uint32_t>(text.text.size())});
    moveAnchors(slice.anchors, text.id, range.from);
}

// Removes the bookmarks that would be gone if the text had been deleted first, and so are not among `left`,
// if a pasted one has got their name.
void removeReplaced(Draft& draft, const AnchorTable& left, const std::vector<AnchorRecord>& pasted) {
    std::unordered_set<std::u16string> names;
    for (const AnchorRecord& record : pasted)
        if (record.anchor.kind == AnchorKind::Bookmark)
            names.insert(foldedName(record.payload->name));
    const Ref<AnchorTable> anchors = draft.document().anchors; // steps replace the document's
    for (std::size_t i = 0; !names.empty() && i < anchors->size(); ++i) {
        const Anchor& anchor = anchors->anchors()[i];
        if (anchor.kind == AnchorKind::Bookmark && !left.find(anchor.id) &&
            names.contains(foldedName(anchors->payload(i)->name)))
            draft.add(SetAnchor{anchor.id});
    }
}

void join(Draft& draft, BlockId first, BlockId second) {
    const Ref<Paragraph> one = findParagraph(draft.document(), first);
    const Ref<Paragraph> two = findParagraph(draft.document(), second);
    if (one && two) // else a step has failed, and so will the transaction
        draft.add(joinOf(*one, *two));
}

// The same as pasteBlocks() with tracking on. `like` is the paragraph with the caret without it.
void pasteTracked(Draft& draft, PreparedSlice& slice, IdSource& ids, Revisions& revisions,
                  const Paragraph& like) {
    addAll(draft, slice.definitions);
    const BlockId first = blockId(slice.blocks.front());
    for (Block& block : slice.blocks)
        block = revisions.inserted(block);
    if (const std::optional<Position> joined =
            revisions.insertBlocks(draft, like, slice.blocks, slice.openEnd, false, ids))
        moveAnchors(slice.anchors, first, *joined);
}

// Puts blocks at the caret, as insertBlocks(), and joins their open ends to what is around them.
void pasteBlocks(Draft& draft, PreparedSlice& slice, IdSource& ids) {
    const Position caret = draft.caret();
    addAll(draft, slice.definitions);
    const std::optional<bool> isSplit = insertBlocks(draft, slice.blocks, ids);
    if (!isSplit)
        return;
    if (slice.openEnd) {
        const BlockId rest = draft.caret().block;
        const Paragraph& last = *std::get<Ref<Paragraph>>(slice.blocks.back());
        draft.moveCaret({last.id, static_cast<std::uint32_t>(last.text.size())});
        join(draft, last.id, rest);
    }
    const auto* first = std::get_if<Ref<Paragraph>>(&slice.blocks.front());
    if (first && *isSplit) {
        join(draft, caret.block, (*first)->id);
        moveAnchors(slice.anchors, (*first)->id, caret);
    }
}

// pasteSlice(), with new names for bookmarks that `named` does not have either.
Result<Transaction> pasteAtSelection(const EditContext& context, const Document& named, const Slice& slice,
                                     DropReport* dropped) {
    const std::optional<Range> range =
        rangeBetween(context.document, context.selection.anchor, context.selection.head);
    if (!range)
        return Transaction{};
    const auto& [from, to] = *range;
    Revisions revisions(context);
    Draft draft = withoutRange(context.document, *range, true, revisions.isOn());

    // The document after the deletion decides, so that a bookmark can take the place of itself. But that has
    // lost a control of which all text was selected.
    const Position caret = draft.caret();
    const bool isInOne = from.block == to.block;
    const bool asLine = isInOne ? isInControl(context.document, from.block, from.offset, to.offset)
                                : isInControl(draft.document(), caret.block, caret.offset, caret.offset);
    Document target = draft.document();
    std::optional<Draft> marked;
    std::optional<BlockPath> place;
    if (revisions.isOn()) {
        marked = revisions.withMarks(*range, true, draft);
        place = findNode(marked->document(), marked->caret().block);
        // Deleted bookmarks stay for now, and with them their names.
        target.anchors = context.document.anchors;
    }
    BookmarkNames names(named, context.wallClock);
    Result<PreparedSlice> result =
        prepareSlice(slice, target, caret, asLine, context.ids, names, place ? &*place : nullptr);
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

    const bool hasTextBefore = !startsSection(draft.document(), caret);
    const std::size_t behind = isText ? 0 : sectionLeft(draft, context.document); // text has no sections
    if (isText && isInOne &&
        revisions.isReplaceable(*findParagraph(context.document, from.block), from.offset, to.offset)) {
        // In one step, so that anchors at its edges stay around the new text.
        draft = Draft(context.document, from);
        pasteText(draft, prepared, *range, revisions);
        if (draft.touchesMarkers()) {
            removeReplaced(draft, *target.anchors, prepared.anchors);
            for (const AnchorRecord& record : std::exchange(prepared.anchors, {}))
                draft.add(SetAnchor{record.anchor.id, record});
            deleteLoneMarkers(draft, context.document);
        }
    } else if (marked) {
        const Ref<Paragraph> like = findParagraph(draft.document(), caret.block);
        draft = *std::move(marked);
        if (isText)
            pasteText(draft, prepared, {draft.caret(), draft.caret()}, revisions);
        else
            pasteTracked(draft, prepared, context.ids, revisions, *like);
    } else if (isText) {
        pasteText(draft, prepared, {caret, caret}, revisions);
    } else {
        pasteBlocks(draft, prepared, context.ids);
    }
    if (const std::size_t losing = draft.placeNewSections(context.document, hasTextBefore, behind);
        losing && dropped)
        (*dropped)[Dropped::HeadersAndFooters] += losing;
    Transaction transaction = draft.finish(UndoLabel::Paste);
    // Last, and not in the draft, where nothing needs them: each costs a walk through the document.
    for (AnchorRecord& record : prepared.anchors)
        transaction.steps.emplace_back(SetAnchor{record.anchor.id, std::move(record)});
    return transaction;
}

} // namespace

Result<Transaction> pasteSlice(const EditContext& context, const Slice& slice, DropReport* dropped) {
    // The cells are empty by then, but a name that was in them is not free.
    if (std::optional<Result<Transaction>> result = inPlaceOfCells(context, [&](const EditContext& first) {
            return pasteAtSelection(first, context.document, slice, dropped);
        }))
        return *std::move(result);
    return pasteAtSelection(context, context.document, slice, dropped);
}

} // namespace de
