#include "app/one_step.h"

#include <cstddef>
#include <utility>

namespace de {

Result<Transaction> inOneStep(const EditContext& context, const std::vector<Command>& commands) {
    Transaction all;
    Document document = context.document;
    Selection selection = context.selection;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        Result<Transaction> made =
            commands[i]({document, selection, context.tracking, context.author, context.clock, context.ids,
                         context.typingProps, context.wallClock});
        if (!made.ok())
            return made.error();
        Transaction& next = made.value();
        if (next.steps.empty())
            continue;
        if (i + 1 < commands.size()) {
            Result<Document> after = applyToCopy(document, next);
            if (!after.ok())
                return after.error();
            document = std::move(after).value();
        }
        selection = next.selectionAfter.value_or(selection);
        if (all.steps.empty())
            all.label = next.label;
        all.steps.insert(all.steps.end(), next.steps.begin(), next.steps.end());
        all.selectionAfter = selection;
    }
    return all;
}

} // namespace de
