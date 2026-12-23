#pragma once

#include "core/base/result.h"
#include "core/commands/slice.h"

#include <cstddef>

namespace de {

// Internal to src/core/commands: the first look at a slice, which may come from a file. Fails if a node, or
// something that every node must have, is missing, if the runs and objects of a paragraph do not fit its
// text, or if a limit in DocumentLimits is exceeded with the slice `depth` blocks deep in its target.
// Whatever else may be wrong, afterwards code may walk and recurse through all stories. What it does not look
// at, the Editor checks after the paste.
Result<void> checkSlice(const Slice& slice, std::size_t depth);

} // namespace de
