#pragma once

#include "core/commands/slice_prepare.h"

#include <cstdint>

// New IDs and references for what is pasted. Internal to src/core/commands.

namespace de {

// Where a section may end, for the blocks of one list (SPEC 4.3, rule 3).
enum class Sections : std::uint8_t { Nowhere, Anywhere, LastParagraph };

// Copies the blocks of `body`, a story of `source` that checkSlice() accepts, for a story of this kind in
// `target`, with the notes, comments and anchors that go with them. What cannot go along is counted.
PreparedSlice renewSlice(const Document& source, const Story& body, const Document& target, Sections sections,
                         StoryKind kind, IdSource& ids, BookmarkNames& names);

} // namespace de
