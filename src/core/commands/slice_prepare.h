#pragma once

#include "core/commands/bookmark_names.h"
#include "core/commands/slice.h"
#include "core/edit/block_path.h"

namespace de {

// Internal to src/core/commands: prepareSlice() for a caller that has already deleted what the paste
// replaces, and with it perhaps the content control around that. `asLine`: the text goes inside an inline
// content control, so that it must be all in one paragraph. With tracking on, `tracked` is where the blocks
// go really, between what was only marked as deleted. Then content controls and contents lists around blocks
// are left out, but not the blocks in them, and so are blocks that Editions does not understand: they cannot
// be marked (SPEC 6.4). `names` gives those of hidden bookmarks whose own is taken.
Result<PreparedSlice> prepareSlice(const Slice& slice, const Document& target, Position at, bool asLine,
                                   IdSource& ids, BookmarkNames& names, const BlockPath* tracked = nullptr);

// Counts an anchor that a paste leaves out, as what it is.
void countDropped(const AnchorRecord& anchor, DropReport& dropped);

// Takes what cannot be pasted out of the blocks, at any depth, which checkSlice() has limited: opaque blocks
// and Wrappers, but not what is in these. With tracking on also FieldBlocks and tables without rows, since
// nothing could mark them (SPEC 6.4). Where such a block stood between two tables, an empty paragraph does.
BlockList withoutUnpasteable(const BlockList& blocks, bool isTracked, DropReport& dropped);

} // namespace de
