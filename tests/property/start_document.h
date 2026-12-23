#pragma once

#include "core/model/document.h"

#include <cstdint>

namespace de::test::property {

// A valid random document, as it could come from a file: nested blocks in the body, a header, two footnotes
// and a comment thread, with styles, lists, merged cells, content controls, fields, pictures, bookmarks and
// tracked changes. The same seed gives the same document with every compiler. Owned by the caller.
// Without revisions, it is the same but for the tracked changes.
Document startDocument(std::uint32_t seed, bool hasRevisions = true);

} // namespace de::test::property
