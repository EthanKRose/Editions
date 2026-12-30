#include "app/one_step.h"

#include <cstddef>
#include <utility>

namespace de {

bool isNeverTracked(UndoLabel label) {
    switch (label) {
    case UndoLabel::ColumnWidths:
    case UndoLabel::ResizeImage:
    case UndoLabel::ImageText:
    case UndoLabel::ImageWrap:
    case UndoLabel::ImageOrder:
    case UndoLabel::MergeCells:
    case UndoLabel::SplitCell:
    case UndoLabel::Columns:
    case UndoLabel::HeaderFooter:
    case UndoLabel::CreateStyle:
    case UndoLabel::ChangeStyle:
    case UndoLabel::DeleteStyle:
        return true;
    default:
        return false;
    }
}

Result<Transaction> inOneStep(const EditContext& context, const std::vector<Command>& commands) {
    Transaction all;
    Document document = context.document;
    Selection selection = context.selection;
    Ref<RunProps> typingProps = context.typingProps;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        Result<Transaction> made = commands[i]({document, selection, context.tracking, context.author,
                                                context.clock, context.ids, typingProps, context.wallClock});
        if (!made.ok())
            return made.error();
        Transaction& next = made.value();
        if (i + 1 < commands.size()) {
            Result<Document> after = applyToCopy(document, next);
            if (!after.ok())
                return after.error();
            document = std::move(after).value();
        }
        // As Editor::run() does it.
        const Selection moved = next.selectionAfter.value_or(selection);
        if (moved != selection || next.typingProps)
            typingProps = next.typingProps;
        selection = moved;
        // The name of the first part, unless a later one is not tracked: the user is told by the name.
        if (all.steps.empty() ||
            (!next.steps.empty() && isNeverTracked(next.label) && !isNeverTracked(all.label)))
            all.label = next.label;
        all.steps.insert(all.steps.end(), next.steps.begin(), next.steps.end());
        all.selectionAfter = selection;
    }
    all.typingProps = typingProps;
    return all;
}

} // namespace de
