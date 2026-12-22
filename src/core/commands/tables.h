#pragma once

#include "core/model/ids.h"
#include "core/model/nodes.h"

#include <vector>

namespace de {

// Restores rule 5 of SPEC 4.3: a merged cell without a cell of the same span above it starts its own merge
// and keeps its content, a grid that is too narrow is extended, and a cell that spans nothing spans one
// column. For every command that removes or resizes rows or cells, once at its end, and for importers. The
// caller must have bounded the columns first, spans and gridBefore and gridAfter included
// (DocumentLimits::tableColumns), because the grid gets an entry for each. Returns the same node if nothing
// is wrong.
Ref<Table> repairTable(const Ref<Table>& table);

// The rows that stay when those go for which `isGoing` holds, one flag per row. Where a merge started in one
// of them, its next cell starts it now, with its own content.
std::vector<Ref<Row>> withoutRows(const std::vector<Ref<Row>>& rows, const std::vector<bool>& isGoing);

} // namespace de
