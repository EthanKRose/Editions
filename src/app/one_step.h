#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"

#include <functional>
#include <vector>

namespace de {

using Command = std::function<Result<Transaction>(const EditContext&)>;

// Whether what a transaction of this name does is never tracked (SPEC 6.4).
bool isNeverTracked(UndoLabel label);

// What the commands do one after the other, as one transaction with the name of the first that does
// something, or of one that is never tracked, so that this can be told. Each gets the document, the selection
// and the look of what is typed next that the one before leaves. It fails if one does.
Result<Transaction> inOneStep(const EditContext& context, const std::vector<Command>& commands);

} // namespace de
