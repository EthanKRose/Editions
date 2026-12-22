#include "core/commands/draft.h"
#include "core/commands/revisions.h"
#include "core/edit/block_path.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <optional>
#include <variant>

namespace de {

namespace {

// The properties that the paragraph has if the tracked change of them is rejected.
const Ref<ParagraphProps>& firstProps(const Paragraph& paragraph) {
    return paragraph.propsChange ? paragraph.propsChange->old : paragraph.props;
}

bool hasOldText(const Paragraph& paragraph) {
    return std::ranges::any_of(paragraph.runs,
                               [](const Run& run) { return !run.marks || !run.marks->inserted; });
}

} // namespace

void rejectParagraphMark(Draft& draft, BlockId id) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!path || !paragraph)
        return;
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index + 1;
    const auto* held = index < siblings.size() ? std::get_if<Ref<Paragraph>>(&siblings.at(index)) : nullptr;
    const Ref<RevisionMarks>& marks = paragraph->mark.marks;
    if (!held || !marks || !marks->inserted) {
        removeParagraphMark(draft, id, true);
        return;
    }
    const Ref<RevisionInfo>& info = marks->inserted->info;
    const Paragraph& next = **held;
    ParagraphAttrs attrs = attrsOf(next);
    const Ref<RevisionMarks>& nextMarks = next.mark.marks;
    // After Enter the first paragraph still has what that changed in the second, with the older records, and
    // Enter leaves a record of all that it changed. The last paragraph of a paste is none of that.
    const bool isProps = next.propsChange && next.propsChange->info == info &&
                         *next.propsChange->old == *firstProps(*paragraph);
    const bool isMark = nextMarks && nextMarks->formatted && nextMarks->formatted->info == info;
    const Ref<PropsChange<RunProps>>& olderLook = marks->formatted;
    if (isProps) {
        attrs.props = paragraph->props;
        attrs.propsChange = paragraph->propsChange;
    }
    if (isMark) {
        RevisionMarks rest = *nextMarks;
        // Without an older record, only that of Enter knows the look: this end is formatted without one.
        attrs.mark.props = olderLook ? paragraph->mark.props : rest.formatted->old;
        rest.formatted = olderLook;
        attrs.mark.marks = rest.inserted || rest.deleted || rest.formatted
                               ? std::make_shared<const RevisionMarks>(rest)
                               : nullptr;
    }
    if (isProps || isMark)
        draft.add(SetBlockAttrs{next.id, attrs});
    // The properties that return with a rejection belong to the old text, or else to the old paragraph end,
    // but pasted paragraphs have others.
    const bool isNextOld = !nextMarks || !nextMarks->inserted;
    const bool isFirstOld = hasOldText(*paragraph) && (!isNextOld || !isAllDeleted(*paragraph));
    const Ref<ParagraphProps> old = isFirstOld          ? firstProps(*paragraph)
                                    : attrs.propsChange ? attrs.propsChange->old
                                                        : attrs.props;
    removeParagraphMark(draft, id, true);
    const Ref<Paragraph> joined = findParagraph(draft.document(), id);
    if (!joined || *firstProps(*joined) == *old)
        return;
    ParagraphAttrs result = attrsOf(*joined);
    result.propsChange =
        *result.props == *old
            ? nullptr
            : std::make_shared<const PropsChange<ParagraphProps>>(PropsChange<ParagraphProps>{info, old});
    draft.add(SetBlockAttrs{id, std::move(result)});
}

} // namespace de
