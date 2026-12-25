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

ParagraphAttrs attrsWithoutEnd(const Paragraph& paragraph, const Ref<RevisionInfo>& info,
                               ParagraphAttrs next) {
    const Ref<RevisionMarks>& marks = paragraph.mark.marks;
    const Ref<RevisionMarks> nextMarks = next.mark.marks;
    // After Enter the first paragraph still has what that changed in the second, with the older records, and
    // Enter leaves a record of all that it changed. The last paragraph of a paste is none of that.
    if (next.propsChange && next.propsChange->info == info &&
        *next.propsChange->old == *firstProps(paragraph)) {
        next.props = paragraph.props;
        next.propsChange = paragraph.propsChange;
    }
    if (nextMarks && nextMarks->formatted && nextMarks->formatted->info == info) {
        RevisionMarks rest = *nextMarks;
        // Without an older record, only that of Enter knows the look: this end is formatted without one.
        const Ref<PropsChange<RunProps>>& olderLook = marks->formatted;
        next.mark.props = olderLook ? paragraph.mark.props : rest.formatted->old;
        rest.formatted = olderLook;
        next.mark.marks = rest.inserted || rest.deleted || rest.formatted
                              ? std::make_shared<const RevisionMarks>(rest)
                              : nullptr;
    }
    // The properties that return with a rejection belong to the old text, or else to the old paragraph end,
    // but pasted paragraphs have others.
    const bool isEmpty = isAllDeleted(paragraph);
    const bool isNextOld = !nextMarks || !nextMarks->inserted;
    const Ref<ParagraphProps> old = hasOldText(paragraph) && (!isNextOld || !isEmpty) ? firstProps(paragraph)
                                    : next.propsChange                                ? next.propsChange->old
                                                                                      : next.props;
    ParagraphAttrs result = isEmpty ? next : attrsOf(paragraph);
    result.mark = next.mark;
    if (*(result.propsChange ? result.propsChange->old : result.props) != *old)
        result.propsChange =
            *result.props == *old
                ? nullptr
                : std::make_shared<const PropsChange<ParagraphProps>>(PropsChange<ParagraphProps>{info, old});
    return result;
}

void rejectParagraphMark(Draft& draft, BlockId id) {
    const std::optional<BlockPath> path = findNode(draft.document(), id);
    const Ref<Paragraph> paragraph = findParagraph(draft.document(), id);
    if (!path || !paragraph)
        return;
    draft.rejectsOwnMark();
    const BlockList& siblings = *path->siblings();
    const std::size_t index = path->levels.front().index + 1;
    const auto* next = index < siblings.size() ? std::get_if<Ref<Paragraph>>(&siblings.at(index)) : nullptr;
    const Ref<RevisionMarks>& marks = paragraph->mark.marks;
    if (next && marks && marks->inserted)
        draft.add(JoinParagraphs{id, (*next)->id,
                                 attrsWithoutEnd(*paragraph, marks->inserted->info, attrsOf(**next))});
    else
        removeParagraphMark(draft, id, true);
}

} // namespace de
