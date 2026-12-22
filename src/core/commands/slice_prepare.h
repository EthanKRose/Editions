#pragma once

#include "core/commands/slice.h"

namespace de {

// Internal to src/core/commands: prepareSlice() for a caller that has already deleted what the paste
// replaces, and with it perhaps the content control around that. `asLine`: the text goes inside an inline
// content control, so that it must be all in one paragraph.
Result<PreparedSlice> prepareSlice(const Slice& slice, const Document& target, Position at, bool asLine,
                                   IdSource& ids);

// Counts an anchor that a paste leaves out, as what it is.
void countDropped(const AnchorRecord& anchor, DropReport& dropped);

} // namespace de
