#pragma once

#include "core/base/result.h"
#include "core/commands/draft.h"
#include "core/commands/tables.h"
#include "core/edit/editor.h"
#include "core/model/ids.h"
#include "core/model/inline.h"
#include "core/model/nodes.h"
#include "core/model/properties.h"

#include <optional>
#include <type_traits>
#include <unordered_set>
#include <utility>

// Internal to src/core/commands: what is put in the place of a selection over several cells
// (selectedCells()).
namespace de {

// The paragraphs in these cells.
std::unordered_set<BlockId> paragraphsOf(const SelectedCells& selected);
// A table with nothing but these cells. One that reaches into the area from above starts in its first row.
Ref<Table> tableOf(const SelectedCells& selected);

// The document with these cells empty, or with `isTracking` their content marked as deleted, and the caret in
// the first one: at its start, or with `caretBehind` behind what is only marked. Rows, columns and cells
// stay. Nothing if the selection is not one over several cells.
std::optional<Draft> withoutCells(const EditContext& context, bool isTracking, bool caretBehind = true);
// The same for these cells of the document, wherever the selection is.
Draft withoutCells(const EditContext& context, const SelectedCells& cells, bool isTracking,
                   bool caretBehind = true);
// How text looks that is put in their place: like the first character in the first of them, or null.
Ref<RunProps> lookOfCells(const EditContext& context);

// Empties the cells and runs the command, which gives a Transaction or a Result of one, with a caret in the
// first of them. Both together are one transaction, or none if the command does nothing. Nothing if the
// selection is not one over several cells: then the command has to do its work itself.
template <class Command>
std::optional<std::invoke_result_t<Command, const EditContext&>> inPlaceOfCells(const EditContext& context,
                                                                                const Command& command) {
    const std::optional<Draft> cleared = withoutCells(context, context.tracking);
    if (!cleared)
        return {};
    const Selection caret{cleared->caret(), cleared->caret()};
    const Ref<RunProps> look = context.typingProps ? context.typingProps : lookOfCells(context);
    auto result = command(EditContext{cleared->document(), caret, context.tracking, context.author,
                                      context.clock, context.ids, look, context.wallClock});
    const auto addTo = [&cleared](Transaction& transaction) {
        if (transaction.steps.empty())
            return;
        const Transaction first = cleared->finish(transaction.label);
        transaction.steps.insert(transaction.steps.begin(), first.steps.begin(), first.steps.end());
    };
    if constexpr (std::is_same_v<decltype(result), Transaction>) {
        addTo(result);
    } else {
        if (result)
            addTo(result.value());
    }
    return result;
}

} // namespace de
