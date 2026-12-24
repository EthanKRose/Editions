#pragma once

#include "core/base/result.h"
#include "core/commands/slice.h"
#include "core/edit/editor.h"

#include <optional>

namespace de {

// Internal to src/core/commands: the part of pasteSlice() for cells that are pasted over a table. Nothing if
// the slice is not one table with several cells, or the selection is not in one table: then it is pasted as
// other content.
//
// Each cell takes the place of all that is in the one at the same place, counted from the first touched one,
// which keeps its own formatting. Rows and columns that are missing are added. Refuses cells that are merged
// in another way than those in their place, and more new cells than maxNewTableCells or columns than
// DocumentLimits::tableColumns. The caret goes behind the content of the last cell.
std::optional<Result<Transaction>> pasteCells(const EditContext& context, const Slice& slice,
                                              DropReport* dropped);

} // namespace de
