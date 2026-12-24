#pragma once

#include "core/base/result.h"
#include "core/edit/editor.h"

#include <functional>
#include <vector>

namespace de {

using Command = std::function<Result<Transaction>(const EditContext&)>;

// What the commands do one after the other, as one transaction with the name of the first that does
// something. Each gets the document, the selection and the look of what is typed next that the one before
// leaves. It fails if one does.
Result<Transaction> inOneStep(const EditContext& context, const std::vector<Command>& commands);

} // namespace de
