#pragma once

#include "core/commands/slice.h"
#include "core/edit/block_path.h"

namespace de {

// Internal to src/core/commands: prepareSlice() for a caller that has already deleted what the paste
// replaces, and with it perhaps the content control around that. `asLine`: the text goes inside an inline
// content control, so that it must be all in one paragraph. With tracking on, `tracked` is where the blocks
// go really, between what was only marked as deleted. Then content controls and contents lists around blocks
// are left out, but not the blocks in them, and so are blocks that Editions does not understand: they cannot
// be marked (SPEC 6.4).
Result<PreparedSlice> prepareSlice(const Slice& slice, const Document& target, Position at, bool asLine,
                                   IdSource& ids, const BlockPath* tracked = nullptr);

// Counts an anchor that a paste leaves out, as what it is.
void countDropped(const AnchorRecord& anchor, DropReport& dropped);

} // namespace de
