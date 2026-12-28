#include "core/commands/resolve_revisions.h"

#include "core/commands/change_resolver.h"
#include "core/commands/change_scope.h"
#include "core/commands/draft.h"
#include "core/commands/notes.h"
#include "core/edit/block_path.h"
#include "core/text/graphemes.h"

#include <cstddef>
#include <optional>
#include <vector>

namespace de {

namespace {

// One step for each story that changes, however many changes there are in it.
void replaceStories(Draft& draft, const Document& now) {
    const Document before = draft.document();
    for (const Ref<Story>& old : before.stories->all()) {
        const Ref<Story> story = now.stories->find(old->id);
        if (story == old)
            continue;
        const std::vector<Block> oldBlocks(old->blocks.begin(), old->blocks.end());
        const std::vector<Block> newBlocks(story->blocks.begin(), story->blocks.end());
        replaceChanged(draft, old->id, 0, oldBlocks, newBlocks, sameNode);
    }
}

// Such a step only knows which paragraphs are left, so the anchors in others, or behind text that went, have
// to be put in their place.
void placeAnchors(Draft& draft, const Document& before, const Document& now) {
    for (const Anchor& old : before.anchors->anchors()) {
        const std::optional<AnchorRecord> wanted = now.anchors->find(old.id);
        if (draft.document().anchors->find(old.id) != wanted)
            draft.add(SetAnchor{old.id, wanted});
    }
}

} // namespace

Transaction resolveRevisions(const EditContext& context, const RevisionFilter& filter,
                             Resolution resolution) {
    const Document& document = context.document;
    const std::optional<ChangeScope> scope = ChangeScope::of(document, filter, resolution);
    if (!scope)
        return {};
    ChangeResolver resolver(*scope, context.ids);
    const Document now = resolver.resolved(document, true);
    Draft draft(document, {});
    replaceStories(draft, now);
    for (const auto& [paragraph, old] : resolver.sectionEnds())
        draft.moveSectionEnd(paragraph, old);
    placeAnchors(draft, document, now);
    if (now.finalSection != document.finalSection)
        draft.add(SetPart{now.finalSection});
    draft.keepHeaders(resolution == Resolution::Reject);
    draft.dropNotes();

    Transaction result =
        draft.finish(resolution == Resolution::Accept ? UndoLabel::AcceptChanges : UndoLabel::RejectChanges);
    result.selectionAfter.reset();
    if (result.steps.empty())
        return result;
    const auto placeOf = [&](Position old) {
        Position place = resolver.placeOf(old);
        if (!findParagraph(draft.document(), place.block)) // in a note that has gone with its reference
            if (const std::optional<BlockPath> path = findNode(document, old.block))
                place = resolver.placeOf(referenceTo(document, path->story->id).value_or(place));
        if (!findParagraph(draft.document(), place.block)) // in a header that nothing shows any more
            place = startOf(*draft.document().stories->body());
        const Ref<Paragraph> paragraph = findParagraph(now, place.block);
        if (paragraph && clusterStart(paragraph->text, place.offset) != place.offset)
            place.offset = static_cast<std::uint32_t>(nextGrapheme(paragraph->text, place.offset));
        return place;
    };
    result.selectionAfter = Selection{placeOf(context.selection.anchor), placeOf(context.selection.head)};
    return result;
}

} // namespace de
